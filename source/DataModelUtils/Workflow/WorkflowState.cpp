#include "WorkflowState.h"

#include "WorkflowAvailability.h"
#include "WorkflowStepArticulation.h"
#include "WorkflowStepAttachments.h"
#include "WorkflowStepFinalPosition.h"
#include "WorkflowStepMatchTeeth.h"
#include "WorkflowStepOcclusalFacial.h"
#include "WorkflowStepRealGingivaGenerator.h"
#include "WorkflowStepSegmentation.h"
#include "WorkflowStepStaging.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <mutex>
#include <optional>

namespace
{

size_t sGetCountOfJaws( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto availableJaws = DataModel::getJawTypes( jawPair );
    return availableJaws.size();
}

std::vector<Workflow::IWorkflowState*> gSteps;

// Steps of Next this product walks, from technical.Workflow.Path
const std::vector<WorkflowType>& sConfiguredPath( const Utils::CaseType caseType )
{
    static const std::vector<WorkflowType> cNone;
    switch ( caseType )
    {
    case Utils::CaseType::Orthodontical:
        return MLHelpers::getConfig<std::vector<WorkflowType>, "technical.Workflow.Path.Orthodontical">();
    case Utils::CaseType::Retainer:
        return MLHelpers::getConfig<std::vector<WorkflowType>, "technical.Workflow.Path.Retainer">();
    case Utils::CaseType::Veneer:
        return MLHelpers::getConfig<std::vector<WorkflowType>, "technical.Workflow.Path.Veneer">();
    case Utils::CaseType::Nightguards:
        return MLHelpers::getConfig<std::vector<WorkflowType>, "technical.Workflow.Path.Nightguards">();
    case Utils::CaseType::Braces:
        return MLHelpers::getConfig<std::vector<WorkflowType>, "technical.Workflow.Path.Braces">();
    default:
        // Next goes by type of revision, a product's (Utils::isProductCaseType): ModelPreparation is of CMS case only
        return cNone;
    }
}

// Configured step left out of path, logged once per case type and step: path is asked for every frame
void sWarnStepLeftOut( const Utils::CaseType caseType, const WorkflowType workflowType, const char* reason )
{
    static std::mutex warnedMutex;
    static std::set<std::pair<Utils::CaseType, WorkflowType>> warned;
    const std::scoped_lock lock( warnedMutex );
    if ( warned.emplace( caseType, workflowType ).second )
        Logs::warn(
            "technical.Workflow.Path.{}: step {} is left out, {}", magic_enum::enum_name( caseType ),
            magic_enum::enum_name( workflowType ), reason );
}

// A run that ran out of steps succeeded only if target is step of case and its step has nothing left: a skipped or
// disabled target would otherwise end run as success with case short of it
MR::Expected<void> sCheckTargetReached(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const WorkflowType stopAfter )
{
    if ( !Workflow::canBeInRun( jawPair->getCaseType(), jawPair, stopAfter ) )
        return MR::unexpected(
            fmt::format( "target stage {} is no step of case", magic_enum::enum_name( stopAfter ) ) );

    // target with nothing to work on has no work either: no teeth is no final position
    const auto target = Workflow::getStep( stopAfter );
    if ( !target || !Workflow::checkWorkflowTypeAvailable( jawPair->getCaseType(), stopAfter, jawPair ) ||
         target->hasWork( jawPair ).hasWork )
        return MR::unexpected(
            fmt::format( "run stopped short of target stage {}", magic_enum::enum_name( stopAfter ) ) );
    return {};
}

// Step run takes itself: step of case, with automatic part, listed and permitted
bool sIsRunStep(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const WorkflowType workflowType )
{
    return Workflow::canBeInRun( caseType, jawPair, workflowType ) && Workflow::isAutomaticStep( workflowType ) &&
        Workflow::checkFastForwardEnabled( caseType, workflowType );
}

} // namespace

namespace Workflow
{

std::string WorkflowStateWithProgress::failReason() const
{
    std::shared_lock guard( failMutex_ );
    return failReason_;
}

void WorkflowStateWithProgress::enableProgress_()
{
    isCanceled_.store( false );

    std::unique_lock guard( failMutex_ );
    failReason_.clear();
}

void WorkflowStateWithProgress::failProgress_( const std::string& reason )
{
    std::unique_lock guard( failMutex_ );
    failReason_ = reason;
}

std::string WorkflowStateWithProgress::permissionDisabledReason() const
{
    if ( const auto check = checkStepPermission( workflowType_ ); !check )
        return check.error();

    return {};
}

std::string WorkflowStateWithProgress::fastForwardDisabledReason( const Utils::CaseType caseType ) const
{
    if ( const auto check = checkFastForwardEnabled( caseType, workflowType_ ); !check )
        return check.error();

    return {};
}

void registerStep( IWorkflowState* const step )
{
    if ( !step || step->getWorkflowType() == WorkflowType::None )
        return;

    // One implementation per step, the first registered keeping the place, as a ribbon item does. A step
    // moved below the plugins and the plugin it came from must not both answer for it unnoticed
    if ( const auto registered = getStep( step->getWorkflowType() ) )
    {
        Logs::warn(
            "Workflow step is already registered, the new one is dropped; kept: {}, dropped: {}",
            registered->stepName(), step->stepName() );
        assert( false );
        return;
    }

    gSteps.push_back( step );
    Logs::info( "Workflow step registered; step: {}", step->stepName() );
}

void registerDefaultSteps()
{
    static std::vector<std::unique_ptr<IWorkflowState>> steps;
    if ( !steps.empty() )
        return;

    steps.push_back( std::make_unique<Articulation::Step>() );
    steps.push_back( std::make_unique<Attachments::Step>() );
    steps.push_back( std::make_unique<FinalPosition::Step>() );
    steps.push_back( std::make_unique<MatchTeeth::Step>() );
    steps.push_back( std::make_unique<OcclusalFacial::Step>() );
    steps.push_back( std::make_unique<RealGingivaGenerator::Step>() );
    steps.push_back( std::make_unique<Segmentation::Step>() );
    steps.push_back( std::make_unique<Staging::Step>() );
    for ( const auto& step : steps )
        registerStep( step.get() );
}

IWorkflowState* getStep( const WorkflowType workflowType )
{
    if ( workflowType == WorkflowType::None )
        return nullptr;

    const auto it = std::find_if(
        gSteps.begin(), gSteps.end(),
        [workflowType]( const IWorkflowState* step ) { return step->getWorkflowType() == workflowType; } );
    return it != gSteps.end() ? *it : nullptr;
}

std::vector<WorkflowType> getWorkflowPath(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const bool bothJaws = sGetCountOfJaws( jawPair ) >= 2;
    const auto stepsOfCaseType = getWorkflowSteps( caseType );
    std::vector<WorkflowType> path;
    for ( const auto workflowType : sConfiguredPath( caseType ) )
    {
        if ( std::ranges::find( stepsOfCaseType, workflowType ) == stepsOfCaseType.end() )
            sWarnStepLeftOut( caseType, workflowType, "it is no step of this case type" );
        else if ( std::ranges::find( path, workflowType ) != path.end() )
            sWarnStepLeftOut( caseType, workflowType, "it is listed twice" );
        // articulation puts one jaw against another
        else if ( bothJaws || workflowType != WorkflowType::Articulation )
            path.push_back( workflowType );
    }
    return path;
}

std::vector<WorkflowType> getWorkflowSteps( const Utils::CaseType caseType )
{
    switch ( caseType )
    {
    case Utils::CaseType::Orthodontical:
    case Utils::CaseType::Braces:
        return {
            WorkflowType::OcclusalFacialSetup,
            WorkflowType::Articulation,
            WorkflowType::Segmentation,
            WorkflowType::MatchTeeth,
            WorkflowType::RealGingiva,
            WorkflowType::FinalPos,
            WorkflowType::Staging,
            WorkflowType::Attachments,
            WorkflowType::Export };
    case Utils::CaseType::Retainer:
        return {
            WorkflowType::OcclusalFacialSetup, WorkflowType::Segmentation, WorkflowType::MatchTeeth,
            WorkflowType::Export };
    case Utils::CaseType::Veneer:
        return { WorkflowType::OcclusalFacialSetup, WorkflowType::Segmentation,    WorkflowType::MatchTeeth,
                 WorkflowType::VeneerTrimLine,      WorkflowType::VeneerGenerator, WorkflowType::VeneerExport };
    case Utils::CaseType::Nightguards:
        return {
            WorkflowType::OcclusalFacialSetup, WorkflowType::Segmentation, WorkflowType::NightguardsGenerator,
            WorkflowType::NightguardsExport };
    default:
        // revision is of product type, ModelPreparation is of CMS case only
        return {};
    }
}

bool canBeInRun(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const WorkflowType workflowType )
{
    const auto steps = getWorkflowSteps( caseType );
    if ( std::ranges::find( steps, workflowType ) == steps.end() )
        return false;
    // articulation puts one jaw against another
    return workflowType != WorkflowType::Articulation || sGetCountOfJaws( jawPair ) >= 2;
}

WorkflowType getNextStep(
    const Utils::CaseType caseType, const WorkflowType workflowType,
    const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto workflowPath = getWorkflowPath( caseType, jawPair );
    const auto it = std::find( workflowPath.begin(), workflowPath.end(), workflowType );
    if ( it != workflowPath.end() && it + 1 != workflowPath.end() )
        return *( it + 1 );
    return WorkflowType::None;
}

IWorkflowState* findFirstStepReadyToWork(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    for ( const auto workflowType : getWorkflowPath( caseType, jawPair ) )
    {
        const auto step = getStep( workflowType );
        if ( step && step->isAvailable() && step->hasWork( jawPair ).hasWork )
            return step;
    }
    return nullptr;
}

IWorkflowState* findFirstStepForFastForward(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    // run goes by its list alone, in its order: articulation after segmentation that sets axes it needs
    for ( const auto workflowType : getFastForwardSteps( caseType ) )
    {
        // step case has not, of user's or not permitted is never work of run
        if ( !sIsRunStep( caseType, jawPair, workflowType ) )
            continue;

        const auto step = getStep( workflowType );
        if ( step && step->isAvailable() && step->hasWork( jawPair ).hasWork )
            return step;
    }
    return nullptr;
}

void runSteps(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const WorkflowType stopAfter, const HeadlessRun& run,
    std::function<void( IWorkflowState* )> onPluginStep, std::function<void( MR::Expected<void> )> onDone )
{
    if ( !jawPair )
        return onDone( MR::unexpected( std::string( "no jaw pair to walk" ) ) );

    IWorkflowState* const step = findFirstStepForFastForward( jawPair->getCaseType(), jawPair );
    // Nothing a run may do is left, or what is left lies past target
    if ( !step || isStepPast( jawPair, step->getWorkflowType(), stopAfter ) )
    {
        auto reached = sCheckTargetReached( jawPair, stopAfter );
        if ( reached )
            Logs::info( "Workflow run: done" );
        else
            Logs::warn( "Workflow run: {}", reached.error() );
        return onDone( std::move( reached ) );
    }
    if ( !step->runsHeadless() )
    {
        Logs::info( "Workflow run: step {} has dialog only, handed over", step->stepName() );
        return onPluginStep( step );
    }

    Logs::info( "Workflow run: step {}", step->stepName() );
    step->runHeadless(
        jawPair, run,
        [jawPair, stopAfter, run, onPluginStep = std::move( onPluginStep ),
         onDone = std::move( onDone )]( MR::Expected<void> done ) mutable
        {
            if ( !done )
                return onDone( std::move( done ) );
            // What step did may give work to any other, so path is asked anew
            runSteps( jawPair, stopAfter, run, std::move( onPluginStep ), std::move( onDone ) );
        } );
}

bool isStepPast(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const WorkflowType workflowType, const WorkflowType stopAfter )
{
    if ( !jawPair )
        return false;
    const auto listed = getFastForwardSteps( jawPair->getCaseType() );
    const auto step = std::ranges::find( listed, workflowType );
    const auto stop = std::ranges::find( listed, stopAfter );
    return step != listed.end() && stop != listed.end() && step > stop;
}

WorkflowType getFastForwardLanding( const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto steps = getFastForwardSteps( caseType );
    for ( auto it = steps.rbegin(); it != steps.rend(); ++it )
    {
        if ( canBeInRun( caseType, jawPair, *it ) )
            return *it;
    }
    return WorkflowType::None;
}

WorkflowType getFastForwardLastAutomaticStep(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto steps = getFastForwardSteps( caseType );
    for ( auto it = steps.rbegin(); it != steps.rend(); ++it )
    {
        if ( sIsRunStep( caseType, jawPair, *it ) )
            return *it;
    }
    return WorkflowType::None;
}

} // namespace Workflow
