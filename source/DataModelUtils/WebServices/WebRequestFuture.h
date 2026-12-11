#pragma once

#include "../exports.h"

#include "MRMesh/MRExpected.h"
#include "MRPch/MRJson.h"
#include "MRViewer/MRViewerFwd.h"

#include <condition_variable>
#include <functional>
#include <optional>

namespace WebServices
{

/// Future-like wrapper for async web requests
class DATAMODELUTILS_CLASS WebRequestFuture
{
public:
    /// wakeViewer - post an empty event when the response arrives, so that handlers waiting on a frame
    /// see it at once. A request nobody watches - telemetry - passes false and lets the viewer sleep
    DATAMODELUTILS_API explicit WebRequestFuture( MR::WebRequest request, const bool wakeViewer = true );

    /// try to get response
    /// returns response value if it is available, or std::nullopt otherwise
    [[nodiscard]] DATAMODELUTILS_API std::optional<Json::Value> operator()();

    /// get response; will wait for the response until it is available
    DATAMODELUTILS_API Json::Value get();
private:
    std::optional<Json::Value> execute_( bool async );
private:
    struct State
    {
        std::mutex mutex;
        std::condition_variable cv;
        std::optional<Json::Value> response;
    };
    std::shared_ptr<State> state_;
};

struct RequestWaitSettings
{
    /// Timeout of the request, milliseconds, which also bounds the wait. Setting it here replaces
    /// whatever the request carries, since a request cannot be asked what timeout it was given; leave
    /// it out only for a request that was given none, and the default of MR::WebRequest applies
    std::optional<int> timeoutMs;
    /// give up after this long while nothing has arrived at all, milliseconds; 0 = only timeoutMs applies.
    /// A download-progress event lifts the limit, so set it only where progress is expected
    int noResponseTimeoutMs = 0;
    /// progress of the response download; set here, not on the request. On the desktop it also stops the download once
    /// the application is ending, if the server gave its size. Its first call lifts the limit above
    MR::ProgressCallback downloadProgress;
    /// stop waiting as soon as it returns true
    std::function<bool()> isCanceled;
    /// wake the viewer when the response arrives; false for a request whose result nobody is waiting to draw -
    /// then the frame the command loop still draws for the response is not counted as user's activity either
    bool wakeViewer = true;
};

/// Send the request and return its response. Off the main thread in the WASM build it goes asynchronously
/// and is waited for: a synchronous request there freezes the browser, gets no timeout and, for a download,
/// answers only after send() has returned. There the deadline is confirmed by the main loop, which delivers the
/// response: while it stands still - background tab, sleeping laptop - the wait goes on. Elsewhere it stays
/// synchronous. A response the wasm wait gave up on - deadline or isCanceled - carries "requestStillRunning": true:
/// nothing stops the request itself, which may still write its output file.
DATAMODELUTILS_API Json::Value sendRequestAndWait( MR::WebRequest request, const RequestWaitSettings& settings );

/// Send the request asynchronously, for a caller that cannot or need not wait - the single threaded wasm build, whose
/// only thread is the main one. @p onResponse gets the response on the main thread, through MR::CommandLoop, after
/// this has returned; the frame drawn for it is not counted as user's activity. Outside wasm MR::WebRequest runs a
/// thread of its own for every such request
DATAMODELUTILS_API void sendRequestAsync(
    MR::WebRequest request, const std::optional<int> timeoutMs,
    std::function<void( const Json::Value& response )> onResponse = {} );

/// The pair of sendRequestAndWait for a caller that does not wait: returns at once, and @p onResponse gets the
/// response on the main thread. On the desktop a worker waits for it through sendRequestAndWait, and the request is
/// made there as well, by @p makeRequest - what it does may wait. Wasm, both builds, makes it in place and sends it by
/// sendRequestAsync, holding no worker: @p makeRequest must not wait there. A request that cannot be made answers as a
/// failed response with its error - as every answer known at once, with the next command of the main thread, never
/// inside this call. Once the application is ending (Threading::requestStop) no response is handed over.
/// @p settings apply in full where a worker waits, through sendRequestAndWait: there the frame drawn for a response
/// with wakeViewer off is not counted as user's activity. Where sendRequestAsync sends it - in wasm, here and in the
/// overloads below - its timeoutMs and isCanceled do: no progress, no limit on silence, and the frame of the response
/// is never counted as user's activity, whatever wakeViewer says. isCanceled is asked before the request goes and when
/// its response comes - a request sent cannot be stopped
DATAMODELUTILS_API void sendRequestWithoutWaiting(
    std::function<MR::Expected<MR::WebRequest>()> makeRequest, RequestWaitSettings settings,
    std::function<void( const Json::Value& response )> onResponse );
/// The same for a request made with the session's access token, handed to @p makeRequest, which builds it whole - the
/// headers of MR::WebRequest are set all at once, so none is added after. The token is renewed without waiting in wasm,
/// both builds, holding no worker (WebAuthorization::getAccessTokenAsync); the desktop renews it on the worker that
/// waits for the request. A token that cannot be had answers as a failed response with its error
DATAMODELUTILS_API void sendRequestWithoutWaiting(
    std::function<MR::Expected<MR::WebRequest>( const std::string& accessToken )> makeRequest,
    RequestWaitSettings settings, std::function<void( const Json::Value& response )> onResponse );
/// The same for a request already made - one that carries no token of the session (a presigned url, a public
/// endpoint, an authorization of its own): a token taken while making it on the main thread could have been renewed
/// there synchronously. In wasm it goes by sendRequestAsync at once, holding no worker; the desktop waits on one
DATAMODELUTILS_API void sendRequestWithoutWaiting(
    MR::WebRequest request, RequestWaitSettings settings,
    std::function<void( const Json::Value& response )> onResponse );

} // namespace WebServices
