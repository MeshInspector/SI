#include "WorkflowAvailability.h"

#include "../ConfigServiceManager.h"
#include "../DataModelCheckers.h"
#include "../i18n.h"
#include "../LibrariesAttachmentsManager.h"
#include "../LibrariesTeethManager.h"
#include "../PermissionsUtils.h"
#include "../WebServices/ConfigurationService.h"

#include <json/value.h>
#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <array>
#include <mutex>

// implementation in WorkflowVeneerAvailability.cpp
extern MR::Expected<void> checkWorkflowVeneerTypeAvailableImpl(
    const WorkflowType workFlowType, const std::shared_ptr<DataModel::JawPair>& jawPair );

namespace
{

// Automatic steps in order each builds on ones before. OcclusalFacialSetup is not here: its points are placed by hand
constexpr std::array cSwitchableSteps{ WorkflowType::Segmentation, WorkflowType::Articulation, WorkflowType::MatchTeeth,
                                       WorkflowType::RealGingiva,  WorkflowType::FinalPos,     WorkflowType::Staging,
                                       WorkflowType::Attachments };

// run asks for steps on its thread while settings change them on main one
std::mutex gChoiceMutex;
Workflow::FastForwardChoice gChoice;

// The right the automatic part of a step needs, from technical.Workflow.FastForward.Steps
struct FastForwardStep
{
    std::string permission;

    MLHELPERS_REFLECTED( ( "Permission", permission ) )
};

// Null for a step with no automatic part: one of the user's, a run only ends in it
const FastForwardStep* sFastForwardStep( const WorkflowType workFlowType )
{
    switch ( workFlowType )
    {
    case WorkflowType::OcclusalFacialSetup:
        return &MLHelpers::getConfig<FastForwardStep, "technical.Workflow.FastForward.Steps.OcclusalFacialSetup">();
    case WorkflowType::Articulation:
        return &MLHelpers::getConfig<FastForwardStep, "technical.Workflow.FastForward.Steps.Articulation">();
    case WorkflowType::Segmentation:
        return &MLHelpers::getConfig<FastForwardStep, "technical.Workflow.FastForward.Steps.Segmentation">();
    case WorkflowType::MatchTeeth:
        return &MLHelpers::getConfig<FastForwardStep, "technical.Workflow.FastForward.Steps.MatchTeeth">();
    case WorkflowType::RealGingiva:
        return &MLHelpers::getConfig<FastForwardStep, "technical.Workflow.FastForward.Steps.RealGingiva">();
    case WorkflowType::FinalPos:
        return &MLHelpers::getConfig<FastForwardStep, "technical.Workflow.FastForward.Steps.FinalPos">();
    case WorkflowType::Staging:
        return &MLHelpers::getConfig<FastForwardStep, "technical.Workflow.FastForward.Steps.Staging">();
    case WorkflowType::Attachments:
        return &MLHelpers::getConfig<FastForwardStep, "technical.Workflow.FastForward.Steps.Attachments">();
    default:
        return nullptr;
    }
}

MR::Expected<void> checkOcclusalFacialSetup( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( const auto check = DataModel::checkJawScanExists( jawPair ); !check )
        return check;
    return {};
}
MR::Expected<void> checkArticulation( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( const auto check = DataModel::checkJawScanExists( jawPair ); !check )
        return check;
    if ( const auto check = DataModel::checkJawScanExists( jawPair, JawType::Upper ); !check )
        return check;
    if ( const auto check = DataModel::checkJawScanExists( jawPair, JawType::Lower ); !check )
        return check;
    return DataModel::checkScansFacialOcclusalAdjusted( jawPair );
}
MR::Expected<void> checkSegmentation( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( const auto check = DataModel::checkJawScanExists( jawPair ); !check )
        return check;
    return {};
}
MR::Expected<void> checkMatchTeeth( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( const auto check = DataModel::checkCrownsExists( jawPair ); !check )
        return check;

    const auto availableJaws = DataModel::getJawTypes( jawPair );
    for ( const auto jawType : availableJaws )
    {
        if ( const auto check = DataModel::checkCrownsExists( jawPair, jawType ); !check )
            return check;
    }
    return {};
}
MR::Expected<void> checkFinalPos( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( const auto check = DataModel::checkTeethExists( jawPair ); !check )
        return check;

    const auto availableJaws = DataModel::getJawTypes( jawPair );
    for ( const auto jawType : availableJaws )
    {
        if ( const auto check = DataModel::checkTeethExists( jawPair, jawType ); !check )
            return check;
    }
    return {};
}
// gingiva is built around teeth matching made, in basis of pair's axes and along its arch
MR::Expected<void> checkRealGingiva( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( const auto check = checkFinalPos( jawPair ); !check )
        return check;
    if ( const auto check = DataModel::checkScansFacialOcclusalAdjusted( jawPair ); !check )
        return check;
    return DataModel::checkArchExists( jawPair );
}
MR::Expected<void> checkStaging( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( const auto check = DataModel::checkTeethExists( jawPair ); !check )
        return check;

    const auto availableJaws = DataModel::getJawTypes( jawPair );
    for ( const auto jawType : availableJaws )
    {
        if ( const auto check = DataModel::checkTeethExists( jawPair, jawType ); !check )
            return check;
    }
    return {};
}
// a tooth on either jaw is enough: attachment goes on a tooth, not on a jaw
MR::Expected<void> checkAttachments( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    return DataModel::checkTeethExists( jawPair, JawType::Unknown );
}
MR::Expected<void> checkExport( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( const auto check = DataModel::checkTeethExists( jawPair ); !check )
        return check;

    const auto availableJaws = DataModel::getJawTypes( jawPair );
    for ( const auto jawType : availableJaws )
    {
        if ( const auto check = DataModel::checkTeethExists( jawPair, jawType ); !check )
            return check;
    }
    return {};
}

MR::Expected<void> checkWorkflowTypeAvailableImpl(
    const WorkflowType workFlowType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    switch ( workFlowType )
    {
    case WorkflowType::OcclusalFacialSetup:
        return checkOcclusalFacialSetup( jawPair );
    case WorkflowType::Articulation:
        return checkArticulation( jawPair );
    case WorkflowType::Segmentation:
        return checkSegmentation( jawPair );
    case WorkflowType::MatchTeeth:
        return checkMatchTeeth( jawPair );
    case WorkflowType::RealGingiva:
        return checkRealGingiva( jawPair );
    case WorkflowType::FinalPos:
        return checkFinalPos( jawPair );
    case WorkflowType::Staging:
        return checkStaging( jawPair );
    case WorkflowType::Export:
        return checkExport( jawPair );
    case WorkflowType::Attachments:
        return checkAttachments( jawPair );
    default:
        return {};
    };
}

// Steps this product lets run take on its own, from technical.Workflow.FastForward.Enabled
const std::vector<WorkflowType>& sConfiguredSteps( const Utils::CaseType caseType )
{
    static const std::vector<WorkflowType> none;
    switch ( caseType )
    {
    case Utils::CaseType::Orthodontical:
        return MLHelpers::getConfig<
            std::vector<WorkflowType>, "technical.Workflow.FastForward.Enabled.Orthodontical">();
    case Utils::CaseType::Retainer:
        return MLHelpers::getConfig<std::vector<WorkflowType>, "technical.Workflow.FastForward.Enabled.Retainer">();
    case Utils::CaseType::Veneer:
        return MLHelpers::getConfig<std::vector<WorkflowType>, "technical.Workflow.FastForward.Enabled.Veneer">();
    case Utils::CaseType::Nightguards:
        return MLHelpers::getConfig<std::vector<WorkflowType>, "technical.Workflow.FastForward.Enabled.Nightguards">();
    case Utils::CaseType::Braces:
        return MLHelpers::getConfig<std::vector<WorkflowType>, "technical.Workflow.FastForward.Enabled.Braces">();
    default:
        // Product nobody described automates nothing, safe way round for one that exports. ModelPreparation
        // lands here and never comes up: matching service types CMS case only, jaw pair stays Orthodontical
        return none;
    }
}

// List of product with choice of user over it. Step switched on goes right after last listed one it follows in
// cSwitchableSteps, first if none: step of user's that ends run stays last
std::vector<WorkflowType> sApplyChoice( std::vector<WorkflowType> steps, const std::map<WorkflowType, bool>& choice )
{
    for ( auto option = cSwitchableSteps.begin(); option != cSwitchableSteps.end(); ++option )
    {
        const auto chosen = choice.find( *option );
        if ( chosen == choice.end() )
            continue;
        if ( !chosen->second )
        {
            std::erase( steps, *option );
            continue;
        }
        if ( std::ranges::find( steps, *option ) != steps.end() )
            continue;
        const auto previous = std::find_if(
            steps.rbegin(), steps.rend(), [option]( const WorkflowType step )
            { return std::find( cSwitchableSteps.begin(), option, step ) != option; } );
        steps.insert( previous.base(), *option );
    }
    return steps;
}

} // namespace

namespace Workflow
{

MR::Expected<void> checkWorkflowTypeAvailable(
    const Utils::CaseType caseType, const WorkflowType workFlowType,
    const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    // real gingiva built alike in every case type, its dialog opens in any
    if ( caseType == Utils::CaseType::Veneer && workFlowType != WorkflowType::RealGingiva )
        return checkWorkflowVeneerTypeAvailableImpl( workFlowType, jawPair );

    return checkWorkflowTypeAvailableImpl( workFlowType, jawPair );
}

MR::Expected<void> checkStepPermission( const WorkflowType workFlowType )
{
    const auto* step = sFastForwardStep( workFlowType );
    return step ? Permissions::checkPermission( step->permission ) : MR::Expected<void>{};
}

bool isAutomaticStep( const WorkflowType workFlowType )
{
    return sFastForwardStep( workFlowType ) != nullptr;
}

std::vector<WorkflowType> getFastForwardSteps( const Utils::CaseType caseType )
{
    const auto& configured = sConfiguredSteps( caseType );
    const std::scoped_lock lock( gChoiceMutex );
    const auto choice = gChoice.find( caseType );
    return choice == gChoice.end() ? configured : sApplyChoice( configured, choice->second );
}

void setFastForwardChoice( const FastForwardChoice& choice )
{
    const std::scoped_lock lock( gChoiceMutex );
    gChoice = choice;
}

FastForwardChoice getFastForwardChoice()
{
    const std::scoped_lock lock( gChoiceMutex );
    return gChoice;
}

void chooseFastForwardStep( const Utils::CaseType caseType, const WorkflowType workFlowType, const bool inRun )
{
    const auto& configured = sConfiguredSteps( caseType );
    const bool inRunByProduct = std::ranges::find( configured, workFlowType ) != configured.end();
    const std::scoped_lock lock( gChoiceMutex );
    auto& steps = gChoice[caseType];
    if ( inRun == inRunByProduct )
        steps.erase( workFlowType );
    else
        steps[workFlowType] = inRun;
    if ( steps.empty() )
        gChoice.erase( caseType );
}

Json::Value serializeFastForwardChoice( const FastForwardChoice& choice )
{
    Json::Value root;
    for ( const auto& [caseType, steps] : choice )
        for ( const auto& [step, inRun] : steps )
            root[std::string( magic_enum::enum_name( caseType ) )][std::string( magic_enum::enum_name( step ) )] =
                inRun;
    return root;
}

FastForwardChoice parseFastForwardChoice( const Json::Value& root )
{
    FastForwardChoice choice;
    if ( !root.isObject() )
        return choice;
    for ( const auto& caseTypeName : root.getMemberNames() )
    {
        const auto caseType = magic_enum::enum_cast<Utils::CaseType>( caseTypeName );
        const auto& steps = root[caseTypeName];
        if ( !caseType || !steps.isObject() )
            continue;
        for ( const auto& stepName : steps.getMemberNames() )
        {
            const auto step = magic_enum::enum_cast<WorkflowType>( stepName );
            if ( step && steps[stepName].isBool() )
                choice[*caseType][*step] = steps[stepName].asBool();
        }
    }
    return choice;
}

std::vector<WorkflowType> getFastForwardOptions(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto path = getWorkflowPath( caseType, jawPair );
    const bool movesTeeth = std::ranges::find( path, WorkflowType::FinalPos ) != path.end();
    std::map<WorkflowType, bool> options;
    for ( const auto step : cSwitchableSteps )
    {
        // path of no jaws lacks Articulation, though case with both would have it
        const bool goesWithMovedTeeth =
            step == WorkflowType::Attachments || ( step == WorkflowType::Articulation && !jawPair );
        if ( goesWithMovedTeeth ? movesTeeth : canBeInRun( path, step ) )
            options[step] = true;
    }
    // all switched on, they stand as run would take them
    auto steps = sApplyChoice( sConfiguredSteps( caseType ), options );
    std::erase_if( steps, [&options]( const WorkflowType step ) { return !options.contains( step ); } );
    return steps;
}

std::vector<WorkflowType> getFastForwardChangedSteps(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto& configured = sConfiguredSteps( caseType );
    const auto inRun = getFastForwardSteps( caseType );
    auto steps = getFastForwardOptions( caseType, jawPair );
    std::erase_if(
        steps,
        [&configured, &inRun]( const WorkflowType step )
        {
            const bool inRunByProduct = std::ranges::find( configured, step ) != configured.end();
            return inRunByProduct == ( std::ranges::find( inRun, step ) != inRun.end() );
        } );
    return steps;
}

MR::Expected<void> checkFastForwardEnabled( const Utils::CaseType caseType, const WorkflowType workFlowType )
{
    const auto enabled = getFastForwardSteps( caseType );
    if ( std::find( enabled.begin(), enabled.end(), workFlowType ) == enabled.end() )
        return MR::unexpected( s_tr( STEP_IS_NOT_RUN_AUTOMATICALLY ) );

    return checkStepPermission( workFlowType );
}

std::vector<std::string> librariesDownloadingForRun( const Utils::CaseType caseType, const WorkflowType stopAfter )
{
    bool teeth = false;
    bool attachments = false;
    for ( const auto step : getFastForwardSteps( caseType ) )
    {
        // auto-cleanup of segmentation fits default library to scan, matching takes it
        teeth = teeth || step == WorkflowType::Segmentation || step == WorkflowType::MatchTeeth;
        attachments = attachments || step == WorkflowType::Attachments;
        if ( step == stopAfter )
            break;
    }

    std::vector<std::string> names;
    if ( ( teeth || attachments ) && ConfigServiceManager::isManifestPending() )
        names.push_back( WebServices::ConfigService::getManifestFileName() );
    if ( teeth )
    {
        const auto& manager = Libraries::LibrariesTeeth::instance();
        const auto defaultName = manager.defaultLibraryName( caseType );
        const auto fetched = manager.downloading( caseType );
        if ( std::ranges::find( fetched, defaultName ) != fetched.end() )
            names.push_back( defaultName );
    }
    if ( attachments )
    {
        const auto fetched = Libraries::LibrariesAttachments::instance().downloading( caseType );
        names.insert( names.end(), fetched.begin(), fetched.end() );
    }
    return names;
}

} // namespace Workflow
