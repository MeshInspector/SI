// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ConsoleScenario.h"

#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/Workflow/WorkflowAvailability.h"

#include "DataModel/JawPair.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <map>
#include <memory>
#include <utility>

namespace
{

std::map<std::string, std::unique_ptr<ConsoleTask::IConsoleScenario>>& sRegistry()
{
    static std::map<std::string, std::unique_ptr<ConsoleTask::IConsoleScenario>> instance;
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

void sStoreResult(
    ConsoleTask::ConsoleScenarioContext& ctx, const ConsoleTask::ConsoleCaseStorage& storage,
    const WorkflowType stopAfter )
{
    ctx.storeResult(
        storage,
        [&ctx, storage, stopAfter]( MR::Expected<void> stored )
        {
            if ( !stored )
                return ctx.fail( stored.error() );
            const std::string inCms = !storage.uploadResult
                ? std::string{}
                : fmt::format(
                      ", saved to CMS, set {}{}", CaseManagement::getCaseStatusAsString( ctx.params().caseStatus ),
                      ctx.params().chargeExport ? ", billed" : "" );
            ctx.succeed(
                fmt::format(
                    "FastForward completed (workflow advanced up to {}{})", magic_enum::enum_name( stopAfter ),
                    inCms ) );
        } );
}

void sRunToTarget(
    ConsoleTask::ConsoleScenarioContext& ctx, const ConsoleTask::ConsoleCaseStorage& storage,
    const WorkflowType stopAfter )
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

// Cases of run one by one; holds itself through callbacks of context till last case is done
class CaseLoop : public std::enable_shared_from_this<CaseLoop>
{
public:
    CaseLoop(
        ConsoleTask::ConsoleScenarioContext& ctx, ConsoleTask::CaseWork work,
        std::function<void( const ConsoleTask::CaseTally& )> onEnd )
      : ctx_( ctx ), work_( std::move( work ) ), onEnd_( std::move( onEnd ) )
    {}

    void next()
    {
        const auto& cases = ctx_.params().cases;
        if ( next_ >= cases.size() )
            return onEnd_( tally_ );
        const ConsoleTask::CaseSource source = cases[next_++];
        Logs::info( "Console run: ({}/{}) {}", next_, cases.size(), source.name() );
        ctx_.openCase(
            source,
            [self = shared_from_this(), source]( const MR::Expected<void>& opened )
            {
                self->work_(
                    source, opened, [self]( const ConsoleTask::CaseOutcome outcome ) { self->done_( outcome ); } );
            } );
    }
private:
    // posted, not called: case after case would otherwise go deeper into stack
    void done_( const ConsoleTask::CaseOutcome outcome )
    {
        ++( outcome == ConsoleTask::CaseOutcome::Ok            ? tally_.ok
                : outcome == ConsoleTask::CaseOutcome::Skipped ? tally_.skipped
                                                               : tally_.failed );
        ctx_.closeCase( [self = shared_from_this()]() { Threading::MainThread::post( [self]() { self->next(); } ); } );
    }

    ConsoleTask::ConsoleScenarioContext& ctx_;
    ConsoleTask::CaseWork work_;
    std::function<void( const ConsoleTask::CaseTally& )> onEnd_;
    ConsoleTask::CaseTally tally_;
    size_t next_ = 0;
};

} // namespace

namespace ConsoleTask
{

ConsoleCaseStorage caseStorage( const ConsoleScenarioParams& params, const ConsoleCaseStorage& byDefault )
{
    return {
        .createCmsCase = params.createCmsCase.value_or( byDefault.createCmsCase ),
        .uploadResult = params.uploadResult.value_or( byDefault.uploadResult ),
        .copyUploadedToFolder = byDefault.copyUploadedToFolder };
}

std::string CaseSource::name() const
{
    return cmsId.empty() ? PathUtils::pathToString( file.stem() ) : cmsId;
}

MR::Expected<void> validateCaseParams(
    const std::string& scenario, const ConsoleScenarioParams& params, const ConsoleCaseStorage& byDefault )
{
    const ConsoleCaseStorage storage = caseStorage( params, byDefault );
    const bool scans = !params.upperScan.empty() || !params.lowerScan.empty();
    if ( params.cases.empty() )
    {
        if ( !scans )
            return MR::unexpected(
                scenario + " requires case or case_id, or at least one of --upper-scan / --lower-scan." );
        if ( storage.uploadResult && !storage.createCmsCase )
            return MR::unexpected(
                scenario + ": result goes to CMS, which needs a case there: give case_id or create_cms_case." );
        return {};
    }
    // scans beside case of CMS are checked once its status is known
    if ( !params.cases.front().cmsId.empty() )
        return {};
    if ( scans )
        return MR::unexpected( scenario + ": case file is continued as it is, scans are only for case made of them." );
    if ( storage.createCmsCase )
        return MR::unexpected( scenario + ": case file is not created in CMS: give create_cms_case false." );
    if ( storage.uploadResult )
        return MR::unexpected(
            scenario + ": result goes to CMS, which needs a case there: give case_id, or upload_result false." );
    return {};
}

void runOverCases( ConsoleScenarioContext& ctx, CaseWork work, std::function<void( const CaseTally& )> onEnd )
{
    std::make_shared<CaseLoop>( ctx, std::move( work ), std::move( onEnd ) )->next();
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
    sRegistry()[std::move( name )] = std::move( scenario );
}

IConsoleScenario* findConsoleScenario( const std::string& name )
{
    const auto it = sRegistry().find( name );
    return it == sRegistry().end() ? nullptr : it->second.get();
}

std::vector<std::string> consoleScenarioNames()
{
    std::vector<std::string> names;
    names.reserve( sRegistry().size() );
    for ( const auto& [name, scenario] : sRegistry() )
        names.push_back( name );
    return names;
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
