#pragma once

#include "../exports.h"

#include "Request.h"
#include "Response.h"

#include "MRMesh/MRExpected.h"
#include "MRPch/MRJson.h"

#include <functional>
#include <optional>
#include <string>

namespace WebServices
{

struct RequestWaitSettings
{
    // Timeout of request, bounds wait too. Replaces what request carries; not set - default of Request applies
    std::optional<int> timeoutMs;
    // Wasm: gives up after this long with nothing arrived; 0 - only timeoutMs applies. Progress of download lifts limit
    int noResponseTimeoutMs = 0;
    // Set here, not on request. On desktop download of known size also stops by it once application is ending
    MR::ProgressCallback downloadProgress;
    // Wait stops as soon as it returns true
    std::function<bool()> isCanceled;
    // false - nobody waits to draw response: its frame is not user's activity
    bool wakeViewer = true;
    // Desktop, not waited for: goes even if application began to end before worker took it, exit waits for it.
    // For request server must get, sign-out
    bool sentAtExit = false;

    bool canceled() const { return isCanceled && isCanceled(); }
};

// Sends request and waits for response, on worker or in console. In wasm wait has deadline of its own, counted only
// while main loop runs. Response given up there has requestStillRunning: request may still write its output file
DATAMODELUTILS_API Response sendRequestAndWait( Request request, const RequestWaitSettings& settings );

// For wasm caller that cannot wait: single threaded build has main thread only. Response comes on main thread, after
// this has returned, its frame is not user's activity. On desktop the same as sendRequestWithoutWaiting
DATAMODELUTILS_API void sendRequestAsync(
    Request request, const std::optional<int> timeoutMs,
    std::function<void( const Response& response )> onResponse = {} );

// Returns at once, response comes on main thread; none comes once application is ending. makeRequest runs on worker on
// desktop, in place in wasm, where it must not wait; its error comes as failed response.
// In wasm only timeoutMs and isCanceled of settings apply
DATAMODELUTILS_API void sendRequestWithoutWaiting(
    std::function<MR::Expected<Request>()> makeRequest, RequestWaitSettings settings,
    std::function<void( const Response& response )> onResponse );
// The same with access token of session, renewed if needed without holding main thread
DATAMODELUTILS_API void sendRequestWithoutWaiting(
    std::function<MR::Expected<Request>( const std::string& accessToken )> makeRequest, RequestWaitSettings settings,
    std::function<void( const Response& response )> onResponse );
// The same for request made already, without token of session: taken on main thread, it could be renewed there
DATAMODELUTILS_API void sendRequestWithoutWaiting(
    Request request, RequestWaitSettings settings, std::function<void( const Response& response )> onResponse );

} // namespace WebServices
