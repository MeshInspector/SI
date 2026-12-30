#ifndef MESHLIB_NO_MCP

#include "McpCaseOperation.h"
#include "McpHelpers.h"

#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModelUtils/Console/FastForwardRun.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/Workflow/WorkflowAvailability.h"

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"
#include "MRViewer/MRProgressBar.h"

#include <magic_enum/magic_enum.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>

namespace
{

constexpr auto cProgressPollPeriod = std::chrono::milliseconds( 100 );

struct FastForwardState
{
    ConsoleTask::FastForwardRun run;
    // read by the thread of the progress dialog
    std::atomic<bool> runEnded = true;
};

// main thread but runEnded; outlives every run it starts
FastForwardState& sState()
{
    static FastForwardState state;
    return state;
}

MR::Expected<std::optional<WorkflowType>> sStopAfterFromArguments( const nlohmann::json& args )
{
    MR::Expected<std::optional<WorkflowType>> stopAfter = std::optional<WorkflowType>{};
    if ( !args.contains( "stopAfter" ) )
        return stopAfter;
    const auto& requested = args["stopAfter"];
    const auto workflowType = requested.is_string()
        ? magic_enum::enum_cast<WorkflowType>( requested.get<std::string>() )
        : std::optional<WorkflowType>{};
    if ( !workflowType || *workflowType == WorkflowType::None )
        stopAfter = MR::unexpected(
            fmt::format(
                "`stopAfter` is a step as `workflow_getState` names it, such as \"MatchTeeth\"; got {}",
                requested.dump() ) );
    else if ( const auto automatic = ConsoleTask::checkTargetIsAutomatic( workflowType, "stopAfter" ); !automatic )
        stopAfter = MR::unexpected( automatic.error() );
    else
        stopAfter = workflowType;
    return stopAfter;
}

// Steps of the run go without dialogs: an open one would work on the same case beside them
MR::Expected<void> sCheckNoStepDialogOpen()
{
    MR::Expected<void> noDialog;
    const auto& plugins = PluginsManager::getAllWorkflowPlugins();
    const auto openStepPlugin = std::find_if(
        plugins.begin(), plugins.end(),
        []( const SmileBasePlugin* plugin ) { return plugin->isActive() || plugin->isInProgress(); } );
    if ( openStepPlugin != plugins.end() )
        noDialog = MR::unexpected(
            fmt::format(
                "The step {} is open or running in SmileInspector: ask the user to finish or close it first.",
                ( *openStepPlugin )->name() ) );
    return noDialog;
}

bool sIsPermittedCloudStep( const WorkflowType workflowType )
{
    return ConsoleTask::asksCloudAi( workflowType ) && Workflow::checkStepPermission( workflowType ).has_value();
}

// AI of the cloud bills a case of the service only: checked before the run, not halfway through it. Without a sign-in
// no cloud step is permitted, and the run would walk past it to fail short of its target
MR::Expected<void> sCheckCloudStepsCanRun( const std::vector<WorkflowType>& stepsAhead )
{
    MR::Expected<void> canRun;
    const auto cloudStep = std::find_if( stepsAhead.begin(), stepsAhead.end(), ConsoleTask::asksCloudAi );
    const auto permittedCloudStep = std::find_if( stepsAhead.begin(), stepsAhead.end(), sIsPermittedCloudStep );
    const bool cloudStepAhead = cloudStep != stepsAhead.end();
    if ( const auto signedIn = cloudStepAhead
             ? McpHelpers::checkSignedIn( fmt::format( "The step {}", magic_enum::enum_name( *cloudStep ) ) )
             : MR::Expected<void>{};
         !signedIn )
        canRun = signedIn;
    else if ( permittedCloudStep != stepsAhead.end() && !DataModel::isCaseOpenedFromCMS() )
        canRun = MR::unexpected(
            fmt::format(
                "The step {} asks AI of the cloud, which bills a case opened from the case management service, and "
                "this case is not one: save it with `case_save` target cms first, or stop before it.",
                magic_enum::enum_name( *permittedCloudStep ) ) );
    return canRun;
}

// Thread of the progress dialog: holds the dialog up while the steps run on the main thread, Cancel stops them
std::function<void()> sHoldProgressWhileRunning()
{
    auto& state = sState();
    while ( !state.runEnded )
    {
        if ( !MR::ProgressBar::callBackSetProgress( 0.0f ) )
            state.run.requestStop();
        std::this_thread::sleep_for( cProgressPollPeriod );
    }
    return [] {};
}

void sOnFastForwardDone( const McpCaseOperation::Finish& finish, const MR::Expected<void>& result )
{
    auto& state = sState();
    state.runEnded = true;
    if ( result )
        finish(
            nlohmann::json::object(
                { { "stoppedAfter", std::string( magic_enum::enum_name( state.run.stopAfter() ) ) } } ) );
    else
        finish( MR::unexpected( result.error() ) );
}

MR::Expected<WorkflowType> sCheckRunCanStart( const std::optional<WorkflowType> stopAfter )
{
    if ( const auto editable = DataModel::checkCaseOpenedAndEditable(); !editable )
        return MR::unexpected( editable.error() );
    if ( const auto noDialog = sCheckNoStepDialogOpen(); !noDialog )
        return MR::unexpected( noDialog.error() );
    const auto jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return MR::unexpected( std::string( "The case has no active setup." ) );
    const auto target = ConsoleTask::resolveFastForwardTarget( stopAfter, jawPair, "stopAfter" );
    if ( !target )
        return MR::unexpected( target.error() );
    if ( const auto cloudStepsCanRun = sCheckCloudStepsCanRun( ConsoleTask::fastForwardStepsAhead( jawPair, *target ) );
         !cloudStepsCanRun )
        return MR::unexpected( cloudStepsCanRun.error() );
    return target;
}

MR::Expected<void> sStartFastForward( const nlohmann::json& args, const McpCaseOperation::Finish& finish )
{
    const auto stopAfter = sStopAfterFromArguments( args );
    if ( !stopAfter )
        return MR::unexpected( stopAfter.error() );
    const auto target = sCheckRunCanStart( *stopAfter );
    if ( !target )
        return MR::unexpected( target.error() );
    McpCaseOperation::setSavedByAgent( false );
    auto& state = sState();
    state.runEnded = false;
    // modal while the steps run: the user can neither close the case nor open a step beside them
    MR::ProgressBar::orderWithMainThreadPostProcessing( _tr( "Auto Prep" ), sHoldProgressWhileRunning );
    state.run.start( *target, std::bind_front( sOnFastForwardDone, finish ) );
    return {};
}

nlohmann::json sWorkflowFastForward( const nlohmann::json& args )
{
    return McpCaseOperation::run( "workflow_fastForward", std::bind_front( sStartFastForward, args ) );
}

MR_ON_INIT
{
    MR::Mcp::getDefaultServer().addTool(
        "workflow_fastForward", "Run Fast Forward",
        "Runs the steps of the workflow of the active setup one after another without their dialogs, as the "
        "`fast-forward` console run does, up to and including `stopAfter`, a step as `workflow_getState` names it; "
        "without it up to the last step Fast Forward is set to run. A target Fast Forward may not run is refused; "
        "steps before it that it may not run are walked past, and a target they leave unreached, or a step on the way "
        "that has a dialog only, ends the run with an error. Refused while a dialog of a step is open, and before the "
        "start when a step on the way asks AI of the cloud while SmileInspector is not signed in or the case was not "
        "opened from the case management service. A progress dialog holds the window while the steps run; its "
        "Cancel ends the run after the step under way. The steps change the case: save it with `case_save` "
        "afterwards. Steps take minutes: busy after 20 s as `case_open`, and the steps done are in "
        "`workflow_getState`.",
        MR::Mcp::Schema::Object{}.addMemberOpt( "stopAfter", MR::Mcp::Schema::String{} ),
        MR::Mcp::Schema::Object{}
            .addMemberOpt( "stoppedAfter", MR::Mcp::Schema::String{} )
            .addMemberOpt( "busy", MR::Mcp::Schema::Bool{} )
            .addMemberOpt( "message", MR::Mcp::Schema::String{} ),
        sWorkflowFastForward, /*readOnly*/ false );
};

} // namespace

#endif
