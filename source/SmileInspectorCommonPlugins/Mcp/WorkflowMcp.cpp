#ifndef MESHLIB_NO_MCP

#include "McpHelpers.h"

#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModelUtils/Workflow/WorkflowAvailability.h"
#include "DataModelUtils/Workflow/WorkflowState.h"

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"

#include <magic_enum/magic_enum.hpp>
#include <nlohmann/json.hpp>

#include <utility>

namespace
{

constexpr const char* STATUS_DONE = "done";
constexpr const char* STATUS_CURRENT = "current";
constexpr const char* STATUS_TO_DO = "to do";
constexpr const char* STATUS_IN_PROGRESS = "in progress";

struct StepState
{
    SmileBasePlugin* plugin = nullptr;
    Workflow::IWorkflowState* workflowState = nullptr; // plugin, or step of no plugin of its own
    std::string unavailableReason;
    bool hasWork = false;
};

std::string sUnavailableReason( const WorkflowType workflowType, const SmileBasePlugin* const plugin )
{
    std::string reason;
    if ( plugin )
        reason = plugin->disableReason();
    else if (
        const auto dataAvailable = Workflow::checkWorkflowTypeAvailable(
            DataModel::getActiveJawPair()->getCaseType(), workflowType, DataModel::getActiveJawPair() );
        !dataAvailable )
        reason = dataAvailable.error();
    return reason;
}

StepState sStepState( const WorkflowType workflowType )
{
    StepState stepState;
    stepState.plugin = PluginsManager::getWorkflowPlugin( workflowType );
    stepState.workflowState = stepState.plugin ? stepState.plugin : Workflow::getStep( workflowType );
    if ( !stepState.workflowState )
        stepState.unavailableReason = "this application has no such step";
    else
        stepState.unavailableReason = sUnavailableReason( workflowType, stepState.plugin );
    stepState.hasWork = stepState.unavailableReason.empty() &&
        stepState.workflowState->hasWork( DataModel::getActiveJawPair() ).hasWork;
    return stepState;
}

// Next opens first step blocked or with work, so a blocked one is where the walk stands too
std::string sStepStatus( const StepState& stepState, const bool currentFound )
{
    std::string status;
    if ( stepState.workflowState && stepState.workflowState->isInProgress() )
        status = STATUS_IN_PROGRESS;
    else if ( !stepState.unavailableReason.empty() )
        status = "unavailable: " + stepState.unavailableReason;
    else if ( !stepState.hasWork )
        status = STATUS_DONE;
    else if ( currentFound )
        status = STATUS_TO_DO;
    else
        status = STATUS_CURRENT;
    return status;
}

bool sIsWhereWalkStands( const std::string& status )
{
    return status != STATUS_DONE && status != STATUS_TO_DO;
}

nlohmann::json sStepInfo( const WorkflowType workflowType, const StepState& stepState, const std::string& status )
{
    // type of jaw pair, as Next goes by: case of CMS may be ModelPreparation
    const auto caseType = DataModel::getActiveJawPair()->getCaseType();
    const std::string stepType( magic_enum::enum_name( workflowType ) );
    auto stepInfo = nlohmann::json::object( {
        { "step", stepType },
        { "name", stepState.workflowState ? stepState.workflowState->stepName() : stepType },
        { "status", status },
        { "automatic",
          Workflow::isAutomaticStep( workflowType ) &&
              Workflow::checkFastForwardEnabled( caseType, workflowType ).has_value() },
    } );
    if ( stepState.plugin )
        stepInfo["plugin"] = stepState.plugin->name();
    if ( stepState.workflowState && !stepState.workflowState->failReason().empty() )
        stepInfo["failReason"] = stepState.workflowState->failReason();
    return stepInfo;
}

nlohmann::json sActiveRevisionWorkflow()
{
    const auto& openCase = DataModel::Case::instance();
    const auto& activeJawPair = DataModel::getActiveJawPair();
    auto steps = nlohmann::json::array();
    bool currentFound = false;
    for ( const auto workflowType : Workflow::getWorkflowPath( activeJawPair->getCaseType(), activeJawPair ) )
    {
        const auto stepState = sStepState( workflowType );
        const auto status = sStepStatus( stepState, currentFound );
        currentFound = currentFound || sIsWhereWalkStands( status );
        steps.push_back( sStepInfo( workflowType, stepState, status ) );
    }
    return nlohmann::json::object( {
        { "revision", openCase.getActiveJawPairIndex() },
        { "name", activeJawPair->getRevisionName() },
        { "steps", std::move( steps ) },
    } );
}

MR::Expected<nlohmann::json> sWorkflowOfActiveRevision()
{
    return McpHelpers::checkCaseOpen().transform( sActiveRevisionWorkflow );
}

nlohmann::json sWorkflowGetState( const nlohmann::json& )
{
    return McpHelpers::runOnMainThreadOrThrow( sWorkflowOfActiveRevision );
}

MR::Mcp::Schema::Object sWorkflowSchema()
{
    std::vector<std::string> stepTypes;
    for ( const auto stepType : magic_enum::enum_names<WorkflowType>() )
        stepTypes.emplace_back( stepType );
    const auto step = MR::Mcp::Schema::Object{}
                          .addMember( "step", MR::Mcp::Schema::String( std::move( stepTypes ) ) )
                          .addMember( "name", MR::Mcp::Schema::String{} )
                          .addMember( "status", MR::Mcp::Schema::String{} )
                          .addMember( "automatic", MR::Mcp::Schema::Bool{} )
                          .addMemberOpt( "plugin", MR::Mcp::Schema::String{} )
                          .addMemberOpt( "failReason", MR::Mcp::Schema::String{} );
    return MR::Mcp::Schema::Object{}
        .addMember( "revision", MR::Mcp::Schema::Number{} )
        .addMember( "name", MR::Mcp::Schema::String{} )
        .addMember( "steps", MR::Mcp::Schema::Array( step ) );
}

MR_ON_INIT
{
    MR::Mcp::getDefaultServer().addTool(
        "workflow_getState", "Read where the case is in its workflow",
        "The workflow path of the active setup of the open case, the steps in the order the user takes them, as the "
        "Next button walks it. `status` is `done` (nothing left to do), `current` (the step Next opens: the first "
        "with work to do), `to do` (work waits past the current step), `in progress` (working right now: wait for "
        "it) or `unavailable: <reason>` - the reason the application gives the user, possibly in the language of "
        "the interface; Next stops at the first such step. `plugin` is the ribbon registration key of the step, "
        "not a command: open the step through the application's UI, `ui_listEntries` then `ui_pressButton` - "
        "`tools_action` is refused. The path depends on the case type; Attachments is a tool, not a step, and is never "
        "listed. `automatic` says whether Fast Forward runs the step by itself. `failReason`, when present, is why "
        "the automatic part of the step last gave up.",
        MR::Mcp::Schema::Object{}, sWorkflowSchema(), sWorkflowGetState, /*readOnly*/ true );
};

} // namespace

#endif
