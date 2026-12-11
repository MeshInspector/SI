#include "WebRequestFuture.h"

#include "../i18n.h"
#include "../MainThread.h"
#include "../Threading.h"
#include "WebAuthorization.h"

#include "MRMesh/MRExpected.h"
#include "MRViewer/MRWebRequest.h"

#include <atomic>
#include <chrono>
#include <thread>

namespace WebServices
{

namespace
{

#ifdef __EMSCRIPTEN__
// What MR::WebRequest gives a request that was told no timeout of its own. A request cannot be asked
// what it carries, so the number is repeated here, to bound the wait by the same moment
constexpr int cDefaultRequestTimeoutMs = 10000;

// How long after the timeout of the request the wait gives up by itself: the platform reports a
// timeout of its own as a response, and this covers it reporting nothing at all
constexpr int cDeadlineExtraMs = 5000;

// How often the waiting thread looks whether the response has arrived
constexpr auto cPollGap = std::chrono::milliseconds( 50 );

// How long after the first ping the second one is sent: a living loop yields to JS many times meanwhile
constexpr auto cConfirmGap = std::chrono::seconds( 1 );
#endif // only the wasm wait below reads these four

Json::Value sFailedResponse( const std::string& error )
{
    Json::Value resp;
    resp["code"] = 0; // the code parseResponse() reads as "the request did not happen"
    resp["error"] = error;
    return resp;
}

#ifdef __EMSCRIPTEN__
Json::Value sGivenUpResponse( const std::string& error )
{
    Json::Value resp = sFailedResponse( error );
    resp["requestStillRunning"] = true;
    return resp;
}
#endif

bool sCanceled( const RequestWaitSettings& settings )
{
    return settings.isCanceled && settings.isCanceled();
}

#ifdef __EMSCRIPTEN__
// Answer known at once - request that cannot be made, token that cannot be had, caller that has cancelled - is handed
// over with next command of main thread, never inside the call that asked. Its frame is no activity of user, as that
// of a response is not. Application that is ending gets none
void sAnswerLater( std::function<void( const Json::Value& response )> onResponse, Json::Value response )
{
    if ( !onResponse )
        return;
    Threading::MainThread::viewer().postOwn(
        [onResponse = std::move( onResponse ), response = std::move( response )]()
        {
            if ( !Threading::stopRequested() )
                onResponse( response );
        } );
}
#endif

#ifdef __EMSCRIPTEN__
// Empty command of the main loop: once it has run, so has everything queued before it
std::shared_ptr<std::atomic<bool>> sPingMainLoop()
{
    Threading::notifyOwnEvent();
    auto done = std::make_shared<std::atomic<bool>>( false );
    Threading::MainThread::viewer().post( [done] { *done = true; } );
    return done;
}
#endif

} // namespace

WebRequestFuture::WebRequestFuture( MR::WebRequest request, const bool wakeViewer /*= true*/ )
  : state_( std::make_shared<State>() )
{
    request.send(
        [state = state_, wakeViewer]( const Json::Value& response )
        {
            {
                std::unique_lock lock( state->mutex );
                state->response = response;
            }
            state->cv.notify_one();

            // this callback may be run after processing other events
            // to be sure that all handlers will receive the result, post one more event
            if ( wakeViewer )
                Threading::MainThread::viewer().wake();
        } );
}

std::optional<Json::Value> WebRequestFuture::operator()()
{
    return execute_( true );
}

Json::Value WebRequestFuture::get()
{
    return *execute_( false );
}

std::optional<Json::Value> WebRequestFuture::execute_( bool async )
{
    std::unique_lock lock( state_->mutex );
    if ( !state_->response && !async )
        state_->cv.wait( lock, [this] { return state_->response.has_value(); } );
    return state_->response;
}

Json::Value sendRequestAndWait( MR::WebRequest request, const RequestWaitSettings& settings )
{
    if ( settings.timeoutMs )
        request.setTimeout( *settings.timeoutMs );

#ifdef __EMSCRIPTEN__
    // A response comes back through the command loop, and only an event loop reads it over and over:
    // without one a wait here would end on the deadline and on nothing else
    const bool loopLaunched = Threading::MainThread::viewer().isLoopRunning();
    if ( loopLaunched && !Threading::isMainThread() )
    {
        auto transferStarted = std::make_shared<std::atomic<bool>>( false );
        auto waiting = std::make_shared<std::atomic<bool>>( true );
        // Only where there is something to report or a deadline to lift: a request cannot be asked what
        // callback it carries, so setting one here would quietly drop the one its owner gave it
        if ( settings.downloadProgress || settings.noResponseTimeoutMs > 0 )
        {
            request.setDownloadProgressCallback(
                [transferStarted, waiting, downloadProgress = settings.downloadProgress]( float progress )
                {
                    *transferStarted = true;
                    if ( !*waiting ) // the caller has moved on, its callback may belong to another operation now
                        return false;
                    return downloadProgress ? downloadProgress( progress ) : true;
                } );
        }
        request.setAsync( true );
        // command loop posts its own event for the response anyway; nobody watching it, its frame is no activity
        if ( !settings.wakeViewer )
            Threading::notifyOwnEvent();
        WebRequestFuture future( std::move( request ), settings.wakeViewer );

        const int timeoutMs = settings.timeoutMs.value_or( cDefaultRequestTimeoutMs );

        const auto startedAt = std::chrono::steady_clock::now();
        const auto deadline = startedAt + std::chrono::milliseconds( timeoutMs + cDeadlineExtraMs );
        const bool capNoResponse = settings.noResponseTimeoutMs > 0;
        const auto noResponseDeadline = startedAt +
            std::chrono::milliseconds( std::min( settings.noResponseTimeoutMs, timeoutMs ) + cDeadlineExtraMs );

        // Response comes back through the command loop, which stands still in a background tab or a sleeping
        // laptop: past the deadline the loop itself confirms it, one ping showing it has run and a second one,
        // sent a while later, that JS has had its turn to queue the response in front of it
        std::shared_ptr<std::atomic<bool>> ping;
        int pingsDone = 0;
        std::chrono::steady_clock::time_point pingDoneAt;

        for ( ;; )
        {
            if ( auto received = future() )
            {
                *waiting = false;
                return *received;
            }
            // the application is ending: no waiting on for a response nobody will take
            if ( ( settings.isCanceled && settings.isCanceled() ) || Threading::stopRequested() )
            {
                *waiting = false;
                return sGivenUpResponse( MR::stringOperationCanceled() );
            }

            const auto moment = std::chrono::steady_clock::now();
            if ( moment > deadline || ( capNoResponse && !*transferStarted && moment > noResponseDeadline ) )
            {
                if ( ping && *ping )
                {
                    pingDoneAt = moment;
                    ping.reset();
                    ++pingsDone;
                }
                // second ping has run with no response before it, or no loop is left to run one
                if ( pingsDone == 2 || !Threading::MainThread::viewer().isLoopRunning() )
                {
                    *waiting = false;
                    return sGivenUpResponse( _tr( "The request got no response, the browser may have blocked it" ) );
                }
                if ( !ping && ( pingsDone == 0 || moment - pingDoneAt >= cConfirmGap ) )
                    ping = sPingMainLoop();
            }

            std::this_thread::sleep_for( cPollGap );
        }
    }
    Logs::warn(
        "sendRequestAndWait cannot wait here, sending the request synchronously; main thread: {}, loop launched: {}",
        Threading::isMainThread(), loopLaunched );
#else
    // synchronous here as everywhere off wasm, and right on a worker or in a console; on the main thread of a window it
    // holds the window still till the answer - said, so that the log shows what is left to move off it
    if ( Threading::MainThread::viewer().isLoopRunning() && Threading::isMainThread() )
        Logs::warn( "sendRequestAndWait on the main thread of the window: it stands still till the response" );
#endif

#ifdef __EMSCRIPTEN__
    if ( settings.downloadProgress )
        request.setDownloadProgressCallback( settings.downloadProgress );
#else
    // a false from it cuts the transfer short in cpr: a download that reports its progress, and whose size the server
    // gave, stops at its next chunk once the application is ending. Not set where none is asked for - MeshLib looks
    // its request up for the callback without its lock, racing every request sent meanwhile
    if ( settings.downloadProgress )
        request.setDownloadProgressCallback( Threading::stoppable( settings.downloadProgress ) );
#endif
    request.setAsync( false );

    // shared, not captured by reference: the platform may answer after this function has returned
    auto resp = std::make_shared<Json::Value>();
    request.send( [resp]( const Json::Value& received ) { *resp = received; } );
    if ( resp->isNull() )
        return sFailedResponse( _tr( "The request got no response" ) );
    return *resp;
}

void sendRequestAsync(
    MR::WebRequest request, const std::optional<int> timeoutMs,
    std::function<void( const Json::Value& response )> onResponse )
{
    if ( timeoutMs )
        request.setTimeout( *timeoutMs );
    request.setAsync( true );
    // the command loop posts an event for the response, and nobody watches it: its frame is no activity
    Threading::notifyOwnEvent();
    request.send(
        [onResponse = std::move( onResponse )]( const Json::Value& response )
        {
            if ( onResponse )
                onResponse( response );
        } );
}

void sendRequestWithoutWaiting(
    std::function<MR::Expected<MR::WebRequest>()> makeRequest, RequestWaitSettings settings,
    std::function<void( const Json::Value& response )> onResponse )
{
#ifdef __EMSCRIPTEN__
    // browser sends request without thread, both builds: it is made in place, and no worker is held for it
    auto request = makeRequest();
    if ( !request )
    {
        sAnswerLater( std::move( onResponse ), sFailedResponse( request.error() ) );
        return;
    }
    sendRequestWithoutWaiting( std::move( *request ), std::move( settings ), std::move( onResponse ) );
#else
    const bool wakeViewer = settings.wakeViewer;
    Threading::runInBackground(
        Threading::MainThread::viewer(),
        [makeRequest = std::move( makeRequest ), settings = std::move( settings ), wakeViewer]()
        {
            auto response = [&]() -> Json::Value
            {
                auto request = makeRequest();
                if ( !request )
                    return sFailedResponse( request.error() );
                // making it may have taken a while - a token renewed -, and the application may be ending meanwhile:
                // its answer would be handed to nobody, so a request that changes something (a charge) is not sent
                if ( Threading::stopRequested() || sCanceled( settings ) )
                    return sFailedResponse( MR::stringOperationCanceled() );
                return sendRequestAndWait( std::move( *request ), settings );
            }();
            // answer nobody waits to draw is still handed over by command of main thread, and viewer draws frame
            // before it runs command: told as our own event here, before it is posted, as MainThread::postOwn does - or
            // a sender that repeats, a poll, keeps a case left alone from ever being inactive
            if ( !wakeViewer )
                Threading::notifyOwnEvent();
            return response;
        },
        [onResponse = std::move( onResponse )]( const Json::Value& response )
        {
            if ( onResponse )
                onResponse( response );
        } );
#endif
}

void sendRequestWithoutWaiting(
    MR::WebRequest request, RequestWaitSettings settings,
    std::function<void( const Json::Value& response )> onResponse )
{
#ifdef __EMSCRIPTEN__
    // the browser sends it asynchronously and answers through the command loop: no worker is held to wait for it.
    // As everywhere, an application that is ending is handed no response. A request cannot be stopped once sent: a
    // caller that cancels meanwhile is told so when its response comes
    if ( Threading::stopRequested() )
        return;
    if ( sCanceled( settings ) )
    {
        sAnswerLater( std::move( onResponse ), sFailedResponse( MR::stringOperationCanceled() ) );
        return;
    }
    const auto timeoutMs = settings.timeoutMs;
    sendRequestAsync(
        std::move( request ), timeoutMs,
        [isCanceled = std::move( settings.isCanceled ),
         onResponse = std::move( onResponse )]( const Json::Value& response )
        {
            if ( !onResponse || Threading::stopRequested() )
                return;
            if ( isCanceled && isCanceled() )
                onResponse( sFailedResponse( MR::stringOperationCanceled() ) );
            else
                onResponse( response );
        } );
#else
    // the desktop waits on a worker: MR::WebRequest would run a thread of its own for an asynchronous request.
    // Shared: the std::function that makes it must be copyable, and it is made once
    auto made = std::make_shared<MR::WebRequest>( std::move( request ) );
    sendRequestWithoutWaiting(
        [made]() -> MR::Expected<MR::WebRequest> { return std::move( *made ); }, std::move( settings ),
        std::move( onResponse ) );
#endif
}

void sendRequestWithoutWaiting(
    std::function<MR::Expected<MR::WebRequest>( const std::string& accessToken )> makeRequest,
    RequestWaitSettings settings, std::function<void( const Json::Value& response )> onResponse )
{
#ifdef __EMSCRIPTEN__
    // the token renewed without waiting, both builds, and the request made with it then sent from where it came
    WebAuthorization::instance().getAccessTokenAsync(
        [makeRequest = std::move( makeRequest ), settings = std::move( settings ),
         onResponse = std::move( onResponse )]( const MR::Expected<std::string>& accessToken ) mutable
        {
            if ( Threading::stopRequested() )
                return;
            if ( !accessToken )
            {
                sAnswerLater( std::move( onResponse ), sFailedResponse( accessToken.error() ) );
                return;
            }
            auto request = makeRequest( *accessToken );
            if ( !request )
            {
                sAnswerLater( std::move( onResponse ), sFailedResponse( request.error() ) );
                return;
            }
            sendRequestWithoutWaiting( std::move( *request ), std::move( settings ), std::move( onResponse ) );
        } );
#else
    // the desktop renews it on the worker that waits for the request
    sendRequestWithoutWaiting(
        [makeRequest = std::move( makeRequest )]() -> MR::Expected<MR::WebRequest>
        {
            const auto accessToken = WebAuthorization::instance().getAccessTokenRefreshIfNeeded();
            if ( !accessToken )
                return MR::unexpected( accessToken.error() );
            return makeRequest( *accessToken );
        },
        std::move( settings ), std::move( onResponse ) );
#endif
}

} // namespace WebServices
