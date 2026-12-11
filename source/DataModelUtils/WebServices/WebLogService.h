#pragma once
#include "../exports.h"

#include "../MainThread.h"

#include "Utils/TaskLoopTimer.h"
#include "Utils/WebLogger.h"

#include <boost/signals2/connection.hpp>

#include <atomic>
#include <string>
#include <vector>

namespace WebServices
{

// Sends what WebLogger collects. Only an access token starts it, never its owner: running before the sign-in ends,
// it would renew the token alongside the authorization task. Made before the sign-in, stopped as the application ends
class WebLogService
{
public:
    DATAMODELUTILS_API static WebLogService& instance();
    // Where a token that came from any thread starts the service: set once, before the sign-in. Every application
    // that makes the service sets it - left unset, two tokens from two threads could start it twice
    DATAMODELUTILS_API void setMainThread( const Threading::MainThread& mainThread );

    // runLastAndStop sends what is collected before stopping - at exit, after Threading::waitBackground; on the desktop
    // in parts while server takes them, in wasm one part, not waited for. Wasm: start and stop on main thread only, as
    // TaskLoopTimer there
    DATAMODELUTILS_API void stop( const bool runLastAndStop = false );

    DATAMODELUTILS_API bool enabled() const;
private:
    WebLogService();
    ~WebLogService() noexcept = default;

    void start_();
    // applies the config to WebLogger and stops the service it turns off; starts nothing
    void applyConfig_();
    void applyConfigAndStart_();

    // Failures in a row of logs or of metrics, each its own, and when the next try is due (steady clock)
    struct Backoff
    {
        std::atomic<int> failures = 0;
        std::atomic<std::chrono::steady_clock::rep> retryAt = 0;
        bool due() const;
    };
    enum class Answer
    {
        Taken,
        Failed, // no answer, or one that may change: the batch goes back to the buffer
        Refused // refused for what it is - 400, 413, 422: dropped
    };

    // the batch of logs and of metrics collected by now; full parts follow while server takes them (desktop)
    void sendBatches_( const std::string& accessToken );
    // whether server took the batch - known on the desktop at return, never in wasm
    bool sendBatch_( std::vector<Logs::Log>&& batch, const std::string& accessToken );
    bool sendBatchMetric_( std::vector<Logs::Metric>&& batch, const std::string& accessToken );
    // how server answered batch of @p count entries; a refusal, first failure of a series and first success after it
    // are logged
    Answer answer_( const Json::Value& response, const size_t count, const char* what, Backoff& backoff );
    // a failure puts the next try off - 2, 4, 8 ... periods, up to 5 minutes -, a batch taken brings ticks back
    void noteAttempt_( Backoff& backoff, const bool reached, const std::string& failure );
    void noteNoToken_( const std::string& error );

    // the last batches, sent at once when the service stops; see stop
    void sendLast_();

    // light tick: hands sending over and waits for nothing
    Utils::Platform::TaskLoopTimer webLogTimer_;
    std::atomic<bool> running_ = false;
    std::atomic<bool> forceSendAllLogs_ = false;
    // desktop: batches handed to background are on their way; ticks meanwhile are skipped
    std::atomic<bool> sending_ = false;
    Backoff logsBackoff_;
    Backoff metricsBackoff_;
    // requests whose answer has not come, and when the last went (steady clock); wasm skips ticks meanwhile
    std::atomic<int> inFlight_ = 0;
    std::atomic<std::chrono::steady_clock::rep> inFlightSince_ = 0;
    // wasm: a token asked for by getAccessTokenAsync has not come yet; main thread only
    bool tokenAwaited_ = false;
    Threading::MainThread mainThread_;
    boost::signals2::scoped_connection dataConnection_;
};

} // namespace WebServices
