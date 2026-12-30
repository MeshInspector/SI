#ifndef MESHLIB_NO_MCP

#include "McpCaseOperation.h"

#include "McpHelpers.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/Console/CaseSession.h"

#include "MRViewer/MRProgressBar.h"

#include <future>
#include <list>

namespace
{

constexpr auto cAnswerWithin = std::chrono::seconds( 20 );

struct LastOperation
{
    std::string toolId;
    std::string state;
    std::string error;
};

// main thread only
struct CaseOperationState
{
    std::unique_ptr<ConsoleTask::CaseSession> session;
    // its case opened: from then on the close of the case ends it
    bool sessionCaseOpen = false;
    // the close of the case gives back the lock of the session itself
    bool lockGoesWithCase = false;
    // sessions giving back their lock after their case closed
    std::list<std::unique_ptr<ConsoleTask::CaseSession>> closingSessions;
    boost::signals2::scoped_connection caseEvents;
    const char* progressTitle = "";
    std::optional<LastOperation> lastOperation;
    McpCaseOperation::Finish runningFinish;
    bool savedByAgent = false;
};

CaseOperationState& sState()
{
    static CaseOperationState state;
    return state;
}

void sFailRunningOperation( const std::string& thrown )
{
    if ( auto finish = std::move( sState().runningFinish ) )
        finish( MR::unexpected( "the operation failed: " + thrown ) );
}

std::function<void()> sWorkUnderProgress( const std::function<void()>& work, std::function<void()> onMainThread )
{
    std::string thrown;
    // MeshLib's bar would show the error itself and drop the answer the agent waits for
    try
    {
        work();
    }
    catch ( const std::exception& exception )
    {
        thrown = exception.what();
    }
    return thrown.empty() ? std::move( onMainThread ) : std::bind_front( sFailRunningOperation, thrown );
}

void sRunUnderProgress( std::function<void()> work, std::function<void()> onMainThread )
{
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        sState().progressTitle, std::bind( sWorkUnderProgress, std::move( work ), std::move( onMainThread ) ) );
}

void sForgetClosingSession( const ConsoleTask::CaseSession* const closing )
{
    sState().closingSessions.remove_if( [closing]( const std::unique_ptr<ConsoleTask::CaseSession>& session )
                                        { return session.get() == closing; } );
}

void sReleaseSession( const bool giveBackLock )
{
    auto& state = sState();
    auto session = std::move( state.session );
    state.sessionCaseOpen = false;
    state.savedByAgent = false;
    if ( !session || !giveBackLock || session->heldLock().empty() )
        return;
    state.progressTitle = _tr( "Close Case" );
    auto* const closing = state.closingSessions.emplace_back( std::move( session ) ).get();
    closing->close( std::bind_front( sForgetClosingSession, closing ) );
}

void sOnCaseEvent( const Event& event )
{
    auto& state = sState();
    if ( !state.session || !state.sessionCaseOpen )
        return;
    if ( event.type() == Event::Type::CaseClosed )
        state.lockGoesWithCase = DataModel::isCaseOpenedFromCMS() && !Application::isDoctorViewer() &&
            DataModel::Case::instance().getCloudCMSId() == state.session->heldLock();
    else if ( event.type() == Event::Type::CasePostClosed )
        sReleaseSession( !state.lockGoesWithCase );
}

using Answer = std::promise<MR::Expected<nlohmann::json>>;

void sFinish( const std::string& toolId, const std::shared_ptr<Answer>& answer, MR::Expected<nlohmann::json> result )
{
    auto& state = sState();
    state.runningFinish = {};
    state.lastOperation = LastOperation{
        .toolId = toolId, .state = result ? "succeeded" : "failed", .error = result ? std::string() : result.error() };
    if ( result && toolId == "case_open" )
        state.sessionCaseOpen = true;
    answer->set_value( std::move( result ) );
}

MR::Expected<nlohmann::json> sStart(
    const std::string& toolId, const McpCaseOperation::Start& start, const std::shared_ptr<Answer>& answer )
{
    auto& state = sState();
    MR::Expected<nlohmann::json> started = nlohmann::json::object();
    if ( state.runningFinish )
        started = MR::unexpected(
            fmt::format(
                "{} is still running: wait for it with `ui_progressStatus`, its result is in `case_getInfo`.",
                state.lastOperation->toolId ) );
    else if ( MR::ProgressBar::isOrdered() )
        started = MR::unexpected(
            std::string( "SmileInspector is busy with an operation: wait with `ui_progressStatus` until it ends." ) );
    else
    {
        state.lastOperation = LastOperation{ .toolId = toolId, .state = "running" };
        state.runningFinish = std::bind_front( sFinish, toolId, answer );
        if ( const auto startedHere = start( state.runningFinish ); !startedHere )
        {
            state.runningFinish = {};
            state.lastOperation.reset();
            started = MR::unexpected( startedHere.error() );
        }
    }
    return started;
}

nlohmann::json sBusy( const std::string& toolId )
{
    return nlohmann::json::object( {
        { "busy", true },
        { "message",
          fmt::format(
              "{} goes on after {} s. Wait with `ui_progressStatus {{waitSeconds: 20}}`, then read `lastOperation` of "
              "`case_getInfo`: while its state is running, wait again.",
              toolId, cAnswerWithin.count() ) },
    } );
}

} // namespace

namespace McpCaseOperation
{

nlohmann::json run( const std::string& toolId, const Start& start )
{
    auto answer = std::make_shared<Answer>();
    auto result = answer->get_future();
    McpHelpers::runOnMainThreadOrThrow( [&toolId, &start, &answer]() { return sStart( toolId, start, answer ); } );
    if ( result.wait_for( cAnswerWithin ) != std::future_status::ready )
        return sBusy( toolId );
    auto finished = result.get();
    if ( !finished )
        throw std::runtime_error( finished.error() );
    return std::move( *finished );
}

ConsoleTask::CaseSession* session()
{
    return sState().sessionCaseOpen ? sState().session.get() : nullptr;
}

ConsoleTask::CaseSession& startSession( const char* progressTitle )
{
    ConsoleTask::RunSettings settings;
    settings.storesCase = true;
    // the doctor viewer never gives back the lock of a case it closes
    settings.lockCases = !Application::isDoctorViewer();
    auto& state = sState();
    if ( !state.caseEvents.connected() )
        state.caseEvents = DataModel::signal().connect( sOnCaseEvent );
    state.progressTitle = progressTitle;
    state.session = std::make_unique<ConsoleTask::CaseSession>( settings, ConsoleTask::CaseNames{} );
    state.session->setBackgroundRunner( sRunUnderProgress );
    state.session->setKeepsLockAfterStore( true );
    state.sessionCaseOpen = false;
    state.savedByAgent = false;
    return *state.session;
}

void dropSession()
{
    sReleaseSession( true );
}

void setProgressTitle( const char* progressTitle )
{
    sState().progressTitle = progressTitle;
}

void runUnderProgress( const char* progressTitle, std::function<void()> work, std::function<void()> onMainThread )
{
    sState().progressTitle = progressTitle;
    sRunUnderProgress( std::move( work ), std::move( onMainThread ) );
}

bool savedByAgent()
{
    return sState().savedByAgent;
}

void setSavedByAgent( const bool saved )
{
    sState().savedByAgent = saved;
}

nlohmann::json lastOperation()
{
    nlohmann::json operation;
    if ( const auto& last = sState().lastOperation )
    {
        operation = nlohmann::json::object( { { "tool", last->toolId }, { "state", last->state } } );
        if ( !last->error.empty() )
            operation["error"] = last->error;
    }
    return operation;
}

} // namespace McpCaseOperation

#endif
