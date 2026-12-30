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

#include "DataModel/DataModelUtils.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <optional>

namespace
{

size_t sGetCountOfJaws( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto availableJaws = DataModel::getJawTypes( jawPair );
    return availableJaws.size();
}

std::vector<Workflow::IWorkflowState*> gSteps;

// built once from the scan, so it needs a step of its own: after the teeth are placed, before staging asks for meshes
void sInsertRealGingivaAfterMatchTeeth( std::vector<WorkflowType>& path )
{
    const auto it = std::find( path.begin(), path.end(), WorkflowType::MatchTeeth );
    if ( it == path.end() )
        return;
    path.insert( it + 1, WorkflowType::RealGingiva );
}

// A run that ran out of steps succeeded only if target is in path and its step has nothing left: a skipped or
// disabled target would otherwise end run as success with case short of it
MR::Expected<void> sCheckTargetReached(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const WorkflowType stopAfter )
{
    const auto path = Workflow::getWorkflowPath( jawPair->getCaseType(), jawPair );
    if ( !Workflow::canBeInRun( path, stopAfter ) )
        return MR::unexpected(
            fmt::format( "target stage {} is not in path of case", magic_enum::enum_name( stopAfter ) ) );

    // target with nothing to work on has no work either: no teeth is no final position
    const auto target = Workflow::getStep( stopAfter );
    if ( !target || !Workflow::checkWorkflowTypeAvailable( jawPair->getCaseType(), stopAfter, jawPair ) ||
         target->hasWork( jawPair ).hasWork )
        return MR::unexpected(
            fmt::format( "run stopped short of target stage {}", magic_enum::enum_name( stopAfter ) ) );
    return {};
}

// Place of a step in order run takes steps - that of list, not of path: articulation after segmentation. Listed step
// is its index, doubled; unlisted one of path goes right after last listed step path puts before it; none if neither
std::optional<size_t> sRunPosition(
    const std::vector<WorkflowType>& listed, const std::vector<WorkflowType>& path, const WorkflowType step )
{
    if ( const auto it = std::find( listed.begin(), listed.end(), step ); it != listed.end() )
        return 2 * size_t( it - listed.begin() ) + 2;
    const auto onPath = std::find( path.begin(), path.end(), step );
    if ( onPath == path.end() )
        return std::nullopt;
    size_t position = 1;
    for ( auto before = path.begin(); before != onPath; ++before )
        if ( const auto it = std::find( listed.begin(), listed.end(), *before ); it != listed.end() )
            position = std::max( position, 2 * size_t( it - listed.begin() ) + 3 );
    return position;
}

// Step a run takes itself: on path or Attachments, with automatic part, listed and permitted
bool sIsRunStep(
    const Utils::CaseType caseType, const std::vector<WorkflowType>& path, const WorkflowType workflowType )
{
    return Workflow::canBeInRun( path, workflowType ) && Workflow::isAutomaticStep( workflowType ) &&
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
    if ( caseType == Utils::CaseType::Veneer )
    {
        return {
            WorkflowType::OcclusalFacialSetup, WorkflowType::Segmentation,    WorkflowType::MatchTeeth,
            WorkflowType::VeneerTrimLine,      WorkflowType::VeneerGenerator, WorkflowType::VeneerExport,
        };
    }
    if ( caseType == Utils::CaseType::Nightguards )
    {
        return {
            WorkflowType::OcclusalFacialSetup, WorkflowType::Segmentation, WorkflowType::NightguardsGenerator,
            WorkflowType::NightguardsExport };
    }

    const bool bothJaws = sGetCountOfJaws( jawPair ) >= 2;
    std::vector<WorkflowType> path;
    if ( caseType == Utils::CaseType::Retainer )
    {
        // Articulation is no step of retainer, with one jaw or two
        path = {
            WorkflowType::OcclusalFacialSetup, WorkflowType::Segmentation, WorkflowType::MatchTeeth,
            WorkflowType::Export };
    }
    else
    {
        path = {
            WorkflowType::OcclusalFacialSetup,
            WorkflowType::Segmentation,
            WorkflowType::MatchTeeth,
            WorkflowType::FinalPos,
            WorkflowType::Staging,
            WorkflowType::Export };
        if ( bothJaws )
            path.insert( path.begin() + 1, WorkflowType::Articulation );
        if ( MLHelpers::getConfig<bool, "technical.Gingiva.AllowRealGingiva">() )
            sInsertRealGingivaAfterMatchTeeth( path );
    }

    return path;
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
    // A run goes in the order the product listed, which is its own and not the path's: it articulates after
    // the segmentation that sets the axes articulation needs, while a walk by hand still offers it first
    const auto& path = getWorkflowPath( caseType, jawPair );
    for ( const auto workflowType : getFastForwardSteps( caseType ) )
    {
        // step off path, of user's or not permitted is never work of run
        if ( !sIsRunStep( caseType, path, workflowType ) )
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
    // next step would read case that is now another one, and bill it
    if ( jawPair != DataModel::getActiveJawPair() )
        return onDone( MR::unexpected( std::string( "the case or its active setup changed during the run" ) ) );
    if ( run.stopRequested && run.stopRequested() )
        return onDone( MR::unexpectedOperationCanceled() );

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
    const auto path = getWorkflowPath( jawPair->getCaseType(), jawPair );
    const auto step = sRunPosition( listed, path, workflowType );
    const auto stop = sRunPosition( listed, path, stopAfter );
    return step && stop && *step > *stop;
}

WorkflowType getFastForwardLanding( const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto& path = getWorkflowPath( caseType, jawPair );
    const auto steps = getFastForwardSteps( caseType );
    for ( auto it = steps.rbegin(); it != steps.rend(); ++it )
    {
        if ( canBeInRun( path, *it ) )
            return *it;
    }
    return WorkflowType::None;
}

bool canBeInRun( const std::vector<WorkflowType>& path, const WorkflowType workflowType )
{
    return workflowType == WorkflowType::Attachments ||
        std::find( path.begin(), path.end(), workflowType ) != path.end();
}

WorkflowType getFastForwardLastAutomaticStep(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto& path = getWorkflowPath( caseType, jawPair );
    const auto steps = getFastForwardSteps( caseType );
    for ( auto it = steps.rbegin(); it != steps.rend(); ++it )
    {
        if ( sIsRunStep( caseType, path, *it ) )
            return *it;
    }
    return WorkflowType::None;
}

} // namespace Workflow
