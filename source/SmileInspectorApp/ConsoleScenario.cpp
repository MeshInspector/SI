// Desktop only: wasm has no command line to ask for a run
#ifndef __EMSCRIPTEN__

#include "ConsoleScenario.h"

#include "DataModelUtils/Workflow/WorkflowAvailability.h"

#include "DataModel/JawPair.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <map>
#include <utility>

namespace SmileInspectorApp
{

namespace
{
// Function-local static so registration from other translation units' static initializers is order-safe.
std::map<std::string, std::unique_ptr<IConsoleScenario>>& registry()
{
    static std::map<std::string, std::unique_ptr<IConsoleScenario>> instance;
    return instance;
}

// Target checked before any work, else AI is paid for a run that fails: on path, listed and permitted
MR::Expected<WorkflowType> sResolveTarget(
    const std::optional<WorkflowType> requestedStop, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const Utils::CaseType caseType = jawPair->getCaseType();
    if ( !requestedStop )
    {
        const WorkflowType last = Workflow::getFastForwardLastAutomaticStep( caseType, jawPair );
        if ( last == WorkflowType::None )
            return MR::unexpected(
                fmt::format(
                    "no step of technical.Workflow.FastForward.Enabled.{} on the path of the case runs on its own",
                    magic_enum::enum_name( caseType ) ) );
        return last;
    }
    const auto path = Workflow::getWorkflowPath( caseType, jawPair );
    if ( !Workflow::canBeInRun( path, *requestedStop ) )
        return MR::unexpected(
            fmt::format( "stop_after {} is not on the path of the case", magic_enum::enum_name( *requestedStop ) ) );
    const auto& listed = Workflow::getFastForwardSteps( caseType );
    if ( std::find( listed.begin(), listed.end(), *requestedStop ) == listed.end() )
        return MR::unexpected(
            fmt::format(
                "stop_after {} is not in technical.Workflow.FastForward.Enabled.{}: a run never does it",
                magic_enum::enum_name( *requestedStop ), magic_enum::enum_name( caseType ) ) );
    if ( !Workflow::checkStepPermission( *requestedStop ) )
        return MR::unexpected(
            fmt::format( "stop_after {}: the user has no right to run it", magic_enum::enum_name( *requestedStop ) ) );
    return *requestedStop;
}

// Needs no case, so goes before case_id case is opened
MR::Expected<void> sCheckTargetIsAutomatic( const std::optional<WorkflowType> requestedStop )
{
    if ( requestedStop && !Workflow::isAutomaticStep( *requestedStop ) )
        return MR::unexpected(
            fmt::format(
                "stop_after {} has no automatic part: a run cannot do it", magic_enum::enum_name( *requestedStop ) ) );
    return {};
}

void sStoreResult( ConsoleScenarioContext& ctx, const ConsoleCaseStorage& storage, const WorkflowType stopAfter )
{
    ctx.storeResult(
        storage,
        [&ctx, storage, stopAfter]( MR::Expected<void> stored )
        {
            if ( !stored )
                return ctx.fail( stored.error() );
            const char* inCms = !storage.uploadResult ? ""
                : ctx.params().chargeExport           ? ", saved to CMS, set DONE, billed"
                                                      : ", saved to CMS, set DONE";
            ctx.succeed(
                fmt::format(
                    "FastForward completed (workflow advanced up to {}{})", magic_enum::enum_name( stopAfter ),
                    inCms ) );
        } );
}

void sRunToTarget( ConsoleScenarioContext& ctx, const ConsoleCaseStorage& storage, const WorkflowType stopAfter )
{
    Logs::info( "Console run: target step {}.", magic_enum::enum_name( stopAfter ) );
    ctx.runFastForwardUntil(
        stopAfter,
        [&ctx, storage, stopAfter]( MR::Expected<void> workflowResult )
        {
            if ( !workflowResult )
                return ctx.fail( workflowResult.error() );
            sStoreResult( ctx, storage, stopAfter );
        } );
}
} // namespace

ConsoleCaseStorage caseStorage( const ConsoleScenarioParams& params, const ConsoleCaseStorage& byDefault )
{
    return {
        .createCmsCase = params.createCmsCase.value_or( byDefault.createCmsCase ),
        .uploadResult = params.uploadResult.value_or( byDefault.uploadResult ),
        .copyUploadedToFolder = byDefault.copyUploadedToFolder };
}

MR::Expected<void> validateCaseParams(
    const std::string& scenario, const ConsoleScenarioParams& params, const ConsoleCaseStorage& byDefault )
{
    if ( params.cmsCaseId.empty() && params.upperScan.empty() && params.lowerScan.empty() )
        return MR::unexpected( scenario + " requires --case-id, or at least one of --upper-scan / --lower-scan." );
    const ConsoleCaseStorage storage = caseStorage( params, byDefault );
    if ( storage.uploadResult && params.cmsCaseId.empty() && !storage.createCmsCase )
        return MR::unexpected(
            scenario + ": result goes to CMS, which needs a case there: give --case-id or create_cms_case." );
    return {};
}

void runFastForwardScenario(
    ConsoleScenarioContext& ctx, const std::optional<WorkflowType> requestedStop, const ConsoleCaseStorage& byDefault )
{
    if ( const auto automatic = sCheckTargetIsAutomatic( requestedStop ); !automatic )
        return ctx.fail( automatic.error() );

    const ConsoleCaseStorage storage = caseStorage( ctx.params(), byDefault );
    // rest of target needs case type and jaws
    auto target = std::make_shared<WorkflowType>( WorkflowType::None );
    auto checkTarget = [requestedStop, target]() -> MR::Expected<void>
    {
        const auto& jawPair = DataModel::getActiveJawPair();
        if ( !jawPair )
            return MR::unexpected( std::string( "no jaw pair in the prepared case" ) );
        const auto resolved = sResolveTarget( requestedStop, jawPair );
        if ( !resolved )
            return MR::unexpected( resolved.error() );
        *target = *resolved;
        return {};
    };
    ctx.prepareCase(
        storage.createCmsCase, std::move( checkTarget ),
        [&ctx, target, storage]( MR::Expected<void> prepared )
        {
            if ( !prepared )
                return ctx.fail( prepared.error() );
            sRunToTarget( ctx, storage, *target );
        } );
}

void registerConsoleScenario( std::unique_ptr<IConsoleScenario> scenario )
{
    if ( !scenario )
        return;
    auto name = scenario->name();
    registry()[std::move( name )] = std::move( scenario );
}

IConsoleScenario* findConsoleScenario( const std::string& name )
{
    const auto it = registry().find( name );
    return it == registry().end() ? nullptr : it->second.get();
}

std::vector<std::string> consoleScenarioNames()
{
    std::vector<std::string> names;
    names.reserve( registry().size() );
    for ( const auto& [name, scenario] : registry() )
        names.push_back( name );
    return names;
}

} // namespace SmileInspectorApp

#endif // !__EMSCRIPTEN__
