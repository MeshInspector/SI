// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ConsoleScenario.h"

#include "DataModelUtils/MainThread.h"

#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

namespace
{

// What other threads ask of loop over cases and tell it
struct LoopState
{
    std::mutex mutex;
    std::optional<ConsoleTask::CaseInWork> inWork;
    bool stopAsked = false;
};

std::map<std::string, std::unique_ptr<ConsoleTask::IConsoleScenario>>& sRegistry()
{
    static std::map<std::string, std::unique_ptr<ConsoleTask::IConsoleScenario>> instance;
    return instance;
}

LoopState& sLoopState()
{
    static LoopState state;
    return state;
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
        if ( !take_() )
        {
            tally_.notStarted = cases.size() - next_;
            return onEnd_( tally_ );
        }
        source_ = cases[next_++];
        Logs::info( "Console run: ({}/{}) {}", next_, cases.size(), source_.name() );
        ctx_.openCase(
            source_, [self = shared_from_this()]( const MR::Expected<ConsoleTask::CaseOpening>& opened )
            { self->onOpened_( opened ); } );
    }
private:
    // Whether there is next case to work on
    bool take_()
    {
        const auto& cases = ctx_.params().cases;
        auto& state = sLoopState();
        const std::lock_guard lock( state.mutex );
        state.inWork.reset();
        if ( next_ >= cases.size() || state.stopAsked )
            return false;
        state.inWork = { .name = cases[next_].name(), .done = next_, .total = cases.size() };
        return true;
    }

    void onOpened_( const MR::Expected<ConsoleTask::CaseOpening>& opened )
    {
        if ( opened && !opened->skipped.empty() )
        {
            Logs::warn( "Console run: {} is skipped: {}", source_.name(), opened->skipped );
            return done_( { ConsoleTask::CaseOutcome::Skipped, opened->skipped } );
        }
        work_(
            source_, opened ? MR::Expected<void>{} : MR::unexpected( opened.error() ),
            [self = shared_from_this()]( const ConsoleTask::CaseResult& result ) { self->done_( result ); } );
    }

    // posted, not called: case after case would otherwise go deeper into stack
    void done_( const ConsoleTask::CaseResult& result )
    {
        count_( result );
        if ( ctx_.params().manyCases() )
            report_( result );
        ctx_.closeCase( [self = shared_from_this()]() { Threading::MainThread::post( [self]() { self->next(); } ); } );
    }

    void count_( const ConsoleTask::CaseResult& result )
    {
        const std::string named = source_.name() + ": " + result.reason;
        switch ( result.outcome )
        {
        case ConsoleTask::CaseOutcome::Ok:
            ++tally_.ok;
            break;
        case ConsoleTask::CaseOutcome::Skipped:
            if ( tally_.skipped++ == 0 )
                tally_.firstSkipped = named;
            break;
        case ConsoleTask::CaseOutcome::Failed:
            if ( tally_.failed++ == 0 )
            {
                tally_.firstFailed = named;
                tally_.failedReason = result.reason;
            }
            break;
        }
    }

    // what context told of this case goes from report of run to entry of case
    void report_( const ConsoleTask::CaseResult& result )
    {
        auto& report = ctx_.report();
        Json::Value entry( Json::objectValue );
        entry["case"] = source_.name();
        entry["status"] = result.outcome == ConsoleTask::CaseOutcome::Ok ? "ok"
            : result.outcome == ConsoleTask::CaseOutcome::Skipped        ? "skipped"
                                                                         : "error";
        if ( !result.reason.empty() )
            entry[result.outcome == ConsoleTask::CaseOutcome::Skipped ? "reason" : "error"] = result.reason;
        for ( const char* const key : { "case_id", "output_url" } )
            report.fields.removeMember( key, &entry[key] );
        report.fieldsOnSuccess.removeMember( "stopped_after", &entry["stopped_after"] );
        for ( const auto& key : entry.getMemberNames() )
            if ( entry[key].isNull() )
                entry.removeMember( key );
        report.fields["case_results"].append( std::move( entry ) );
        report.fields["cases"]["ok"] = Json::UInt64( tally_.ok );
        report.fields["cases"]["skipped"] = Json::UInt64( tally_.skipped );
        report.fields["cases"]["failed"] = Json::UInt64( tally_.failed );
        // after each case: run that hangs or dies still tells which cases it has done
        report.write( false, "interrupted after " + source_.name() );
    }

    ConsoleTask::ConsoleScenarioContext& ctx_;
    ConsoleTask::CaseWork work_;
    std::function<void( const ConsoleTask::CaseTally& )> onEnd_;
    ConsoleTask::CaseTally tally_;
    ConsoleTask::CaseSource source_;
    size_t next_ = 0;
};

// Steps of workOnCases on one case
struct CaseSteps
{
    ConsoleTask::CaseCheck check;
    ConsoleTask::CaseAction action;
};

ConsoleTask::CaseResult sResultOf( const MR::Expected<void>& done )
{
    return done ? ConsoleTask::CaseResult() : ConsoleTask::CaseResult( ConsoleTask::CaseOutcome::Failed, done.error() );
}

void sWorkOnCase(
    ConsoleTask::ConsoleScenarioContext& ctx, const std::shared_ptr<const CaseSteps>& steps,
    const ConsoleTask::CaseSource& source, const std::function<void( ConsoleTask::CaseResult )>& done )
{
    if ( const auto checked = steps->check ? steps->check() : MR::Expected<void>{}; !checked )
        return done( sResultOf( checked ) );
    const auto store = [&ctx, done]( const MR::Expected<void>& worked )
    {
        if ( !worked )
            return done( sResultOf( worked ) );
        ctx.storeResult( [done]( const MR::Expected<void>& stored ) { done( sResultOf( stored ) ); } );
    };
    ctx.prepareCase(
        [steps, source, done, store]( const MR::Expected<void>& prepared )
        {
            if ( !prepared )
                return done( sResultOf( prepared ) );
            steps->action( source, store );
        } );
}

} // namespace

namespace ConsoleTask
{

std::string skipReason( const OpenStatus open, const std::optional<std::string>& cardStatus )
{
    const auto status = CaseManagement::isNewCase( cardStatus ) ? CaseManagement::CaseStatus::NEW
                                                                : CaseManagement::getCaseStatusByString( *cardStatus );
    CaseManagement::CaseStatus wanted = status;
    switch ( open )
    {
    case OpenStatus::Any:
        break;
    case OpenStatus::New:
        wanted = CaseManagement::CaseStatus::NEW;
        break;
    case OpenStatus::InProgress:
        wanted = CaseManagement::CaseStatus::IN_PROGRESS;
        break;
    case OpenStatus::Done:
        wanted = CaseManagement::CaseStatus::DONE;
        break;
    }
    if ( status == wanted )
        return {};
    return fmt::format(
        "status {}, {} is taken", cardStatus.value_or( CaseManagement::getCaseStatusAsString( status ) ),
        CaseManagement::getCaseStatusAsString( wanted ) );
}

CaseManagement::CaseStatus resultStatus(
    const std::optional<CaseManagement::CaseStatus> given, const std::optional<std::string>& cardStatus )
{
    if ( given )
        return *given;
    const auto status = CaseManagement::getCaseStatusByString( cardStatus.value_or( "" ) );
    return status == CaseManagement::CaseStatus::DONE ? status : CaseManagement::CaseStatus::IN_PROGRESS;
}

std::string CaseSource::name() const
{
    if ( !cmsId.empty() )
        return cmsId;
    if ( !file.empty() )
        return PathUtils::pathToString( file.stem() );
    // not by path: URL may carry signature
    return names.caseName.empty() ? "console_run" : names.caseName;
}

MR::Expected<void> resultOfCases( const CaseTally& tally, const AllSkipped allSkipped )
{
    const size_t total = tally.ok + tally.skipped + tally.failed;
    if ( tally.notStarted > 0 )
        return MR::unexpected(
            fmt::format(
                "stopped on request: {} of {} cases done, {} not started", total, total + tally.notStarted,
                tally.notStarted ) +
            ( tally.failed > 0 ? fmt::format( "; {} failed: {}", tally.failed, tally.firstFailed ) : "" ) );
    if ( total == 0 )
        return MR::unexpected( std::string( "no case to work on" ) );
    if ( tally.failed > 0 )
        return MR::unexpected(
            total == 1 ? tally.failedReason
                       : fmt::format( "{} of {} cases failed: {}", tally.failed, total, tally.firstFailed ) );
    if ( tally.ok == 0 && allSkipped == AllSkipped::Fails )
        return MR::unexpected( "no case to work on: " + tally.firstSkipped );
    return {};
}

void runOverCases( ConsoleScenarioContext& ctx, CaseWork work, std::function<void( const CaseTally& )> onEnd )
{
    {
        auto& state = sLoopState();
        const std::lock_guard lock( state.mutex );
        state.stopAsked = false;
    }
    std::make_shared<CaseLoop>( ctx, std::move( work ), std::move( onEnd ) )->next();
}

std::optional<CaseInWork> caseInWork()
{
    auto& state = sLoopState();
    const std::lock_guard lock( state.mutex );
    return state.inWork;
}

void stopAfterCase()
{
    auto& state = sLoopState();
    const std::lock_guard lock( state.mutex );
    state.stopAsked = true;
}

void workOnCases(
    ConsoleScenarioContext& ctx, CaseCheck check, CaseAction action,
    std::function<void( const MR::Expected<void>& )> onEnd )
{
    const auto steps = std::make_shared<const CaseSteps>( CaseSteps{ std::move( check ), std::move( action ) } );
    runOverCases(
        ctx,
        [&ctx, steps](
            const CaseSource& source, const MR::Expected<void>& opened, const std::function<void( CaseResult )>& done )
        {
            if ( !opened )
                return done( sResultOf( opened ) );
            sWorkOnCase( ctx, steps, source, done );
        },
        [onEnd = std::move( onEnd )]( const CaseTally& tally ) { onEnd( resultOfCases( tally ) ); } );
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
