#ifdef __EMSCRIPTEN__

#include "../MainThread.h"
#include "../Threading.h"
#include "RequestSending.h"
#include "WebAuthorization.h"

#include "Utils/FatalErrors.h"

#include "MRViewer/MRWebRequest.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

// Sending through MR::WebRequest: browser sends, all JS side of it is in MeshLib

namespace
{

// Timeout Request has when told none: request cannot be asked what it carries
constexpr int cDefaultRequestTimeoutMs = 10000;
// Browser reports timeout as response; wait gives up this long after it, if nothing was reported at all
constexpr int cDeadlineExtraMs = 5000;
constexpr std::chrono::milliseconds cPollGap{ 50 };
// Between two pings of main loop: living loop yields to JS many times meanwhile
constexpr std::chrono::seconds cConfirmGap{ 1 };

// Shared by thread that waits and callbacks of request, which may outlive wait
struct Answer
{
    std::mutex mutex;
    std::optional<WebServices::Response> response;
    std::atomic<bool> transferStarted = false;
    std::atomic<bool> waitedFor = true;
};

void sPut( Answer& answer, const WebServices::Response& response )
{
    std::lock_guard lock( answer.mutex );
    answer.response = response;
}

std::optional<WebServices::Response> sTake( Answer& answer )
{
    std::lock_guard lock( answer.mutex );
    return answer.response;
}

WebServices::Response sGivenUpResponse( const std::string& error )
{
    return { .error = error, .requestStillRunning = true };
}

// Answer known at once comes with next command of main thread, never inside call that asked
void sAnswerLater(
    std::function<void( const WebServices::Response& response )> onResponse, WebServices::Response response )
{
    if ( !onResponse )
        return;
    Threading::MainThread::postOwn(
        [onResponse = std::move( onResponse ), response = std::move( response )]()
        {
            if ( !Threading::stopRequested() )
                onResponse( response );
        } );
}

// Set once main loop has run everything queued before
std::shared_ptr<std::atomic<bool>> sPingMainLoop()
{
    Threading::notifyOwnEvent();
    auto done = std::make_shared<std::atomic<bool>>( false );
    Threading::MainThread::post( [done] { *done = true; } );
    return done;
}

MR::WebRequest::Method sMethodOfMeshLib( const WebServices::Request::Method method )
{
    switch ( method )
    {
    case WebServices::Request::Method::Get:
        return MR::WebRequest::Method::Get;
    case WebServices::Request::Method::Post:
        return MR::WebRequest::Method::Post;
    case WebServices::Request::Method::Patch:
        return MR::WebRequest::Method::Patch;
    case WebServices::Request::Method::Put:
        return MR::WebRequest::Method::Put;
    case WebServices::Request::Method::Delete:
        return MR::WebRequest::Method::Delete;
    }
    MLHelpers::fatalError( "Unknown method of request" );
}

// Response comes through main loop, which stands still in background tab or sleeping laptop. Past deadline loop is
// pinged twice: first ping shows it runs, second, later, that JS had its turn to queue response before it
class LoopCheck
{
public:
    // Asked again and again: true once no response can come any more
    bool passed()
    {
        const auto now = std::chrono::steady_clock::now();
        if ( ping_ && *ping_ )
        {
            ping_.reset();
            pingDoneAt_ = now;
            ++pingsDone_;
        }
        if ( pingsDone_ == 2 || !Threading::MainThread::isLoopRunning() )
            return true;
        if ( !ping_ && ( pingsDone_ == 0 || now - pingDoneAt_ >= cConfirmGap ) )
            ping_ = sPingMainLoop();
        return false;
    }
private:
    std::shared_ptr<std::atomic<bool>> ping_;
    std::chrono::steady_clock::time_point pingDoneAt_;
    int pingsDone_ = 0;
};

WebServices::Response sWaitForAnswer( Answer& answer, const WebServices::RequestWaitSettings& settings )
{
    const auto startedAt = std::chrono::steady_clock::now();
    const int timeoutMs = settings.timeoutMs.value_or( cDefaultRequestTimeoutMs );
    const auto deadline = startedAt + std::chrono::milliseconds( timeoutMs + cDeadlineExtraMs );
    const int silenceMs =
        settings.noResponseTimeoutMs > 0 ? std::min( settings.noResponseTimeoutMs, timeoutMs ) : timeoutMs;
    const auto silenceDeadline = startedAt + std::chrono::milliseconds( silenceMs + cDeadlineExtraMs );

    LoopCheck loopCheck;
    for ( ;; )
    {
        if ( auto response = sTake( answer ) )
            return *response;
        if ( settings.canceled() || Threading::stopRequested() )
            return sGivenUpResponse( MR::stringOperationCanceled() );

        const auto now = std::chrono::steady_clock::now();
        const bool late = now > deadline || ( !answer.transferStarted && now > silenceDeadline );
        if ( late && loopCheck.passed() )
            return sGivenUpResponse( _tr( "The request got no response, the browser may have blocked it" ) );
        std::this_thread::sleep_for( cPollGap );
    }
}

} // namespace

namespace WebServices
{

void Request::send_( ResponseCallback onResponse, const bool async )
{
    Request sent = std::exchange( *this, Request{} );

    MR::WebRequest request( std::move( sent.url_ ) );
    request.setMethod( sMethodOfMeshLib( sent.method_ ) );
    request.setTimeout( sent.timeoutMs_ );
    request.setParameters( std::move( sent.parameters_ ) );
    request.setHeaders( std::move( sent.headers_ ) );
    request.setBody( std::move( sent.body_ ) );
    request.setInputPath( std::move( sent.inputPath_ ) );
    request.setOutputPath( std::move( sent.outputPath_ ) );
    request.setUploadProgressCallback( std::move( sent.uploadProgress_ ) );
    request.setDownloadProgressCallback( std::move( sent.downloadProgress_ ) );
    request.setAsync( async );
    request.setLogName( std::move( sent.logName_ ) );
    request.send( fromJsonCallback( std::move( onResponse ) ) );
}

Response sendRequestAndWait( Request request, const RequestWaitSettings& settings )
{
    if ( settings.timeoutMs )
        request.setTimeout( *settings.timeoutMs );

    auto answer = std::make_shared<Answer>();
    const bool loopLaunched = Threading::MainThread::isLoopRunning();
    if ( !loopLaunched || Threading::isMainThread() )
    {
        Logs::warn(
            "sendRequestAndWait cannot wait here, sending the request synchronously; main thread: {}, loop launched: {}",
            Threading::isMainThread(), loopLaunched );
        if ( settings.downloadProgress )
            request.setDownloadProgressCallback( settings.downloadProgress );
        request.send_( [answer]( const Response& response ) { sPut( *answer, response ); }, false );
        return sTake( *answer ).value_or( Response{ .error = _tr( "The request got no response" ) } );
    }

    // only where it is needed: callback that request carries would be lost
    if ( settings.downloadProgress || settings.noResponseTimeoutMs > 0 )
    {
        request.setDownloadProgressCallback(
            [answer, downloadProgress = settings.downloadProgress]( const float progress )
            {
                answer->transferStarted = true;
                // caller has moved on: its callback may belong to another operation now
                if ( !answer->waitedFor )
                    return false;
                return downloadProgress ? downloadProgress( progress ) : true;
            } );
    }
    // command loop posts event of its own for response
    if ( !settings.wakeViewer )
        Threading::notifyOwnEvent();
    request.send_(
        [answer, wakeViewer = settings.wakeViewer]( const Response& response )
        {
            sPut( *answer, response );
            // callback may run after other events: one more, so that all handlers see response
            if ( wakeViewer )
                Threading::MainThread::wake();
        },
        true );
    auto response = sWaitForAnswer( *answer, settings );
    answer->waitedFor = false;
    return response;
}

void sendRequestAsync(
    Request request, const std::optional<int> timeoutMs, std::function<void( const Response& response )> onResponse )
{
    if ( timeoutMs )
        request.setTimeout( *timeoutMs );
    // command loop posts event for response, and nobody watches it
    Threading::notifyOwnEvent();
    request.send_( std::move( onResponse ), true );
}

void sendRequestWithoutWaiting(
    std::function<MR::Expected<Request>()> makeRequest, RequestWaitSettings settings,
    std::function<void( const Response& response )> onResponse )
{
    auto request = makeRequest();
    if ( !request )
    {
        sAnswerLater( std::move( onResponse ), { .error = request.error() } );
        return;
    }
    sendRequestWithoutWaiting( std::move( *request ), std::move( settings ), std::move( onResponse ) );
}

void sendRequestWithoutWaiting(
    std::function<MR::Expected<Request>( const std::string& accessToken )> makeRequest, RequestWaitSettings settings,
    std::function<void( const Response& response )> onResponse )
{
    WebAuthorization::instance().getAccessTokenAsync(
        [makeRequest = std::move( makeRequest ), settings = std::move( settings ),
         onResponse = std::move( onResponse )]( const MR::Expected<std::string>& accessToken ) mutable
        {
            if ( Threading::stopRequested() )
                return;
            if ( !accessToken )
            {
                sAnswerLater( std::move( onResponse ), { .error = accessToken.error() } );
                return;
            }
            sendRequestWithoutWaiting(
                [&makeRequest, &accessToken] { return makeRequest( *accessToken ); }, std::move( settings ),
                std::move( onResponse ) );
        } );
}

void sendRequestWithoutWaiting(
    Request request, RequestWaitSettings settings, std::function<void( const Response& response )> onResponse )
{
    if ( Threading::stopRequested() )
        return;
    if ( settings.canceled() )
    {
        sAnswerLater( std::move( onResponse ), { .error = MR::stringOperationCanceled() } );
        return;
    }
    const auto timeoutMs = settings.timeoutMs;
    sendRequestAsync(
        std::move( request ), timeoutMs,
        [settings = std::move( settings ), onResponse = std::move( onResponse )]( const Response& response )
        {
            if ( !onResponse || Threading::stopRequested() )
                return;
            // request sent cannot be stopped: caller that canceled meanwhile is told so now
            if ( settings.canceled() )
                onResponse( { .error = MR::stringOperationCanceled() } );
            else
                onResponse( response );
        } );
}

} // namespace WebServices

#endif // __EMSCRIPTEN__
