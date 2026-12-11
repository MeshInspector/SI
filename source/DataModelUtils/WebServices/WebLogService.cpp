#include "WebLogService.h"

#include "../Application.h"
#include "WebAuthorization.h"
#include "WebRequestFuture.h"
#include "WebSettings.h"

#include "MRViewer/MRWebRequest.h"

namespace
{

const WebServices::WebLogServiceSettings& sSettings()
{
    return WebServices::getEnvironment().webLogParams;
}

// Entries of one request: a buffer filled while server was out of reach goes in parts, not in one huge body
constexpr size_t cMaxEntriesPerRequest = 500;
// Parts sent one after another while server takes them full - what was put off, or the last of all at exit
constexpr int cMaxPartsAtOnce = 20;
// Longest pause between tries while sending fails
constexpr std::chrono::seconds cMaxRetryPause{ 300 };
// At exit no part starts this long after the first: the window is gone, the process waits. A part under way ends as
// its requests do, each within its timeout
constexpr std::chrono::seconds cMaxSendAtExit{ 10 };
// Wasm: a batch whose answer has not come this long after its timeout is taken as lost, and ticks go on
constexpr std::chrono::seconds cLostAnswerMargin{ 30 };

std::chrono::steady_clock::rep sSteadyNow()
{
    return std::chrono::steady_clock::now().time_since_epoch().count();
}

// Nobody waits for telemetry, and frame it would wake is frame drawn for nothing
WebServices::RequestWaitSettings sLogRequestSettings()
{
    return { .timeoutMs = sSettings().sendInterval * 1000, .wakeViewer = false };
}

// Desktop: worker of background waits for each batch, one at a time. Wasm, both builds: tick comes on main thread,
// where batch is not waited for - browser sends it, and frame of its response is not counted as activity
void sSendBatch( MR::WebRequest req, const std::function<void( const Json::Value& )>& onResponse )
{
#ifdef __EMSCRIPTEN__
    WebServices::sendRequestAsync( std::move( req ), sLogRequestSettings().timeoutMs, onResponse );
#else
    onResponse( WebServices::sendRequestAndWait( std::move( req ), sLogRequestSettings() ) );
#endif
}

} // namespace

namespace WebServices
{

WebLogService::WebLogService()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::AccessTokenReceived )
            {
                // may come from another thread, the worker of this service among them when it renews the token; a
                // token that comes before the window appears starts sending then, what is collected meanwhile waits
                // a token is renewed every few minutes with nobody at the case: its frame is no activity
                mainThread_.postOwn( [this] { applyConfigAndStart_(); } );
            }
            else if ( event.type() == Event::Type::ConfigParamsChanged )
            {
                applyConfigAndStart_();
            }
            else if ( event.type() == Event::Type::CasePreload )
            {
                if ( const auto eventData = reinterpret_cast<EventDataCasePreload*>( event.data() ) )
                {
                    Logs::WebLogger::setCaseId( eventData->cloudId );
                }
            }
            else if ( event.type() == Event::Type::CaseOpened )
            {
                Logs::WebLogger::setCaseId( DataModel::Case::instance().getCloudCMSId() );
            }
            else if ( event.type() == Event::Type::CasePostClosed )
            {
                Logs::WebLogger::setCaseId( {} );
            }
        } );
    // WebLogger collects from the start: a config that turns it off must reach it before any token comes, if ever
    applyConfig_();
}

WebLogService& WebLogService::instance()
{
    static WebLogService sInstance;
    return sInstance;
}

void WebLogService::setMainThread( const Threading::MainThread& mainThread )
{
    mainThread_ = mainThread;
}

void WebLogService::start_()
{
    if ( running_ )
        return;

    if ( !sSettings().enabled )
        return;

    // On shared timer: light, waits for nothing
    auto tick = [this]()
    {
        // sending failed: tries go rarer till one succeeds
        if ( !logsBackoff_.due() && !metricsBackoff_.due() )
            return true;
#ifdef __EMSCRIPTEN__
        // a batch still on its way: a newer one sent meanwhile and failed too would go back before it. One whose
        // answer never comes would hold all after it: past its timeout and a margin it is taken as lost
        if ( inFlight_ > 0 )
        {
            const auto lostAfter =
                std::chrono::milliseconds( sLogRequestSettings().timeoutMs.value_or( 0 ) ) + cLostAnswerMargin;
            if ( sSteadyNow() - inFlightSince_ <
                 std::chrono::duration_cast<std::chrono::steady_clock::duration>( lostAfter ).count() )
                return true;
            Logs::warn( "Web log: answer of a batch did not come, the batch is taken as lost" );
            inFlight_ = 0;
        }
        // main thread, both builds, may not wait for token renewed: batch goes when token comes
        // a renewal lasting several ticks: one batch waits for it, not one of each tick
        if ( tokenAwaited_ )
            return true;
        tokenAwaited_ = true;
        WebAuthorization::instance().getAccessTokenAsync(
            [this]( const MR::Expected<std::string>& accessToken )
            {
                tokenAwaited_ = false;
                if ( !accessToken )
                    noteNoToken_( accessToken.error() );
                // the service stopped while the token was renewed sends nothing - but the last flush it asked for
                else if ( running_ || forceSendAllLogs_ )
                    sendBatches_( *accessToken );
            } );
#else
        // previous batches still on their way: next tick tries again
        if ( sending_.exchange( true ) )
            return true;
        // the flag goes with the work, run or skipped as the application ends
        std::shared_ptr<void> clearSending( nullptr, [this]( void* ) { sending_ = false; } );
        // worker waits for token and responses: nothing goes back to main thread, no frame
        Threading::runInBackground(
            mainThread_,
            [this, clearSending]()
            {
                const auto accessToken = WebAuthorization::instance().getAccessTokenRefreshIfNeeded();
                if ( !accessToken )
                    noteNoToken_( accessToken.error() );
                // application is ending: what is left goes with stop( true )
                else if ( !Threading::stopRequested() )
                    sendBatches_( *accessToken );
            } );
#endif
        return true;
    };
    forceSendAllLogs_ = false;
    running_ = true;
    webLogTimer_.start( tick, sSettings().sendInterval * 1000 );
    // what start of session collected goes now, not a period later: tab closed meanwhile would lose it
    tick();
    Logs::info( "Web log service started" );
}

void WebLogService::stop( const bool runLastAndStop )
{
    if ( !running_ )
        return;
    Logs::info( "Web log service stopping..." );
    running_ = false;
    webLogTimer_.stop();
    if ( runLastAndStop )
    {
        forceSendAllLogs_ = true;
        sendLast_();
    }
}

void WebLogService::sendLast_()
{
#ifdef __EMSCRIPTEN__
    // sent, not waited for
    WebAuthorization::instance().getAccessTokenAsync(
        [this]( const MR::Expected<std::string>& accessToken )
        {
            if ( accessToken )
                sendBatches_( *accessToken );
        } );
#else
    // at exit, after waitBackground: no batch of tick is on its way any more. Caller waits for this one here
    if ( const auto accessToken = WebAuthorization::instance().getAccessTokenRefreshIfNeeded() )
        sendBatches_( *accessToken );
#endif
}

bool WebLogService::enabled() const
{
    return sSettings().enabled;
}

bool WebLogService::Backoff::due() const
{
    return sSteadyNow() >= retryAt;
}

void WebLogService::sendBatches_( const std::string& accessToken )
{
    auto& logger = Logs::WebLogger::instance();
    const auto startedAt = std::chrono::steady_clock::now();
    // desktop: full parts one after another while server takes them - what was put off goes too, and at exit all
    // that is left, for cMaxSendAtExit at most; wasm: one part each, the next tick sends the next
    for ( int part = 0; part < cMaxPartsAtOnce; ++part )
    {
        if ( forceSendAllLogs_ && std::chrono::steady_clock::now() - startedAt > cMaxSendAtExit )
            return;
        bool more = false;
        // application is ending: what is left goes with stop( true ), which is not stopped so. Asked before a batch
        // is taken from the buffer, not after
        if ( !forceSendAllLogs_ && Threading::stopRequested() )
            return;
        // at exit one try whatever the backoff says: there is no later
        if ( forceSendAllLogs_ || logsBackoff_.due() )
        {
            auto batch = logger.extractBatch( forceSendAllLogs_ ? 1 : sSettings().batchSize, cMaxEntriesPerRequest );
            const bool full = batch.size() >= cMaxEntriesPerRequest;
            more = sendBatch_( std::move( batch ), accessToken ) && full;
        }
        if ( !forceSendAllLogs_ && Threading::stopRequested() )
            return;
        if ( forceSendAllLogs_ || metricsBackoff_.due() )
        {
            auto batch = logger.extractBatchMetric( 1, cMaxEntriesPerRequest );
            const bool full = batch.size() >= cMaxEntriesPerRequest;
            more = ( sendBatchMetric_( std::move( batch ), accessToken ) && full ) || more;
        }
        if ( !more )
            return;
    }
}

WebLogService::Answer WebLogService::answer_(
    const Json::Value& response, const size_t count, const char* what, Backoff& backoff )
{
    const int code = response.isObject() ? response["code"].asInt() : 0;
    if ( code >= 200 && code < 300 )
    {
        noteAttempt_( backoff, true, {} );
        return Answer::Taken;
    }
    const auto failure = fmt::format(
        "{} of {} entries, code {}, {}", what, count, code,
        response.isObject() ? response["error"].asString() : std::string() );
    // refused for what it is: sent again it is refused again, and holds back all that came after it. The server
    // answers, so tries go back to every tick - but nothing was sent
    if ( code == 400 || code == 413 || code == 422 )
    {
        backoff.retryAt = 0;
        backoff.failures = 0;
        Logs::warn( "Web log: {} refused by server and dropped", failure );
        return Answer::Refused;
    }
    // no answer, or one that may change - a moment of the server, a gateway, a deploy: sent again it may pass
    noteAttempt_( backoff, false, failure );
    return Answer::Failed;
}

void WebLogService::noteNoToken_( const std::string& error )
{
    const auto failure = "no access token: " + error;
    noteAttempt_( logsBackoff_, false, failure );
    noteAttempt_( metricsBackoff_, false, failure );
}

void WebLogService::noteAttempt_( Backoff& backoff, const bool reached, const std::string& failure )
{
    if ( reached )
    {
        backoff.retryAt = 0;
        if ( backoff.failures.exchange( 0 ) > 0 )
            Logs::info( "Web log is sent again" );
        return;
    }
    // 2, 4, 8 ... periods, at most cMaxRetryPause
    const int failures = std::min( ++backoff.failures, 10 );
    const auto pause =
        std::min( std::chrono::seconds( std::int64_t( sSettings().sendInterval ) << failures ), cMaxRetryPause );
    backoff.retryAt = sSteadyNow() + std::chrono::duration_cast<std::chrono::steady_clock::duration>( pause ).count();
    // once for a series: each try of it would add a line of its own to what is not sent
    if ( failures == 1 )
        Logs::warn( "Web log not sent: {}; kept, tries go rarer till one succeeds", failure );
}

bool WebLogService::sendBatch_( std::vector<Logs::Log>&& batch, const std::string& accessToken )
{
    if ( batch.empty() )
        return false;

    for ( auto& log : batch )
    {
        // After first successful authorization we need to fill missing details in logs collected
        if ( log.serviceName.empty() )
            log.serviceName = Application::name();
        if ( log.serviceVersion.empty() )
            log.serviceVersion = Application::version();
        if ( log.environment.empty() )
            log.environment = getEnvironment().name;
    }

    Json::Value payload;
    payload["items"] = MLHelpers::JsonReflection::serializeObject( batch );

    Json::StreamWriterBuilder writer;
    std::string json = Json::writeString( writer, payload );
    // kept till the answer: a batch not taken goes back to the buffer
    auto sent = std::make_shared<std::vector<Logs::Log>>( std::move( batch ) );
    auto taken = std::make_shared<bool>( false );

    MR::WebRequest req( sSettings().url );
    req.setMethod( MR::WebRequest::Method::Post );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
    req.setBody( json );

    if ( Logs::isLevelEnabled( spdlog::level::trace ) )
        Logs::trace( "Logs request body: {}", payload.toStyledString() );

    inFlightSince_ = sSteadyNow();
    ++inFlight_;
    sSendBatch(
        std::move( req ),
        [this, sent, taken]( const Json::Value& resp )
        {
            if ( inFlight_ > 0 )
                --inFlight_;
            if ( Logs::isLevelEnabled( spdlog::level::trace ) )
                Logs::trace( "Logs response: {}", resp.toStyledString() );
            const auto answer = answer_( resp, sent->size(), "batch of logs", logsBackoff_ );
            if ( answer == Answer::Failed )
                Logs::WebLogger::instance().returnBatch( std::move( *sent ) );
            *taken = answer == Answer::Taken;
        } );
    // the desktop has the answer by now; wasm gets it later
    return *taken;
}

bool WebLogService::sendBatchMetric_( std::vector<Logs::Metric>&& batch, const std::string& accessToken )
{
    if ( batch.empty() )
        return false;

    Json::Value payload;
    payload["items"] = MLHelpers::JsonReflection::serializeObject( batch );

    Json::StreamWriterBuilder writer;
    std::string json = Json::writeString( writer, payload );
    auto sent = std::make_shared<std::vector<Logs::Metric>>( std::move( batch ) );
    auto taken = std::make_shared<bool>( false );

    MR::WebRequest req( sSettings().urlMetric );
    req.setMethod( MR::WebRequest::Method::Post );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
    req.setBody( json );

    if ( Logs::isLevelEnabled( spdlog::level::debug ) )
        Logs::debug( "Metrics request body: {}", payload.toStyledString() );

    inFlightSince_ = sSteadyNow();
    ++inFlight_;
    sSendBatch(
        std::move( req ),
        [this, sent, taken]( const Json::Value& resp )
        {
            if ( inFlight_ > 0 )
                --inFlight_;
            if ( Logs::isLevelEnabled( spdlog::level::debug ) )
                Logs::debug( "Metrics response: {}", resp.toStyledString() );
            const auto answer = answer_( resp, sent->size(), "batch of metrics", metricsBackoff_ );
            if ( answer == Answer::Failed )
                Logs::WebLogger::instance().returnBatchMetric( std::move( *sent ) );
            *taken = answer == Answer::Taken;
        } );
    return *taken;
}

void WebLogService::applyConfig_()
{
    const auto& settings = sSettings();
    const auto webLogLevelOpt = magic_enum::enum_cast<spdlog::level::level_enum>( settings.logLevel );
    Logs::WebLogger::instance().setEnabled( settings.enabled );
    Logs::WebLogger::setLogLevel( webLogLevelOpt && settings.enabled ? *webLogLevelOpt : spdlog::level::off );
    Logs::WebLogger::setEnvironment( getEnvironment().name );

    if ( !settings.enabled )
        stop( false );
}

void WebLogService::applyConfigAndStart_()
{
    applyConfig_();
    start_();
}

} // namespace WebServices
