#include "WebLogger.h"

#include "SensitiveLogger.h"

#include "MRMesh/MRSystem.h"

namespace
{

static const char* logLevels[spdlog::level::level_enum::n_levels] = { "TRACE", "DEBUG",    "INFO", "WARN",
                                                                      "ERROR", "CRITICAL", "OFF" };

// Entries kept while server does not take them - network down for long; the oldest go first
constexpr size_t cMaxBuffered = 5000;

// Drops the oldest entries above cMaxBuffered and adds their count to @p dropped. A tenth above it is let in first, so
// that a full buffer is not shifted on every new entry
template <typename T>
void sKeepNewest( std::vector<T>& buffer, size_t& dropped )
{
    if ( buffer.size() <= cMaxBuffered + cMaxBuffered / 10 )
        return;
    const auto extra = buffer.size() - cMaxBuffered;
    buffer.erase( buffer.begin(), buffer.begin() + extra );
    dropped += extra;
}

// The oldest @p limit entries of @p buffer, moved out of it
template <typename T>
std::vector<T> sTakeOldest( std::vector<T>& buffer, const size_t limit )
{
    std::vector<T> batch;
    if ( buffer.size() <= limit )
    {
        batch.swap( buffer );
        return batch;
    }
    const auto end = buffer.begin() + limit;
    batch.assign( std::make_move_iterator( buffer.begin() ), std::make_move_iterator( end ) );
    buffer.erase( buffer.begin(), end );
    return batch;
}

// @p batch, then what @p buffer got meanwhile, all in @p buffer
template <typename T>
void sPutBefore( std::vector<T>& buffer, std::vector<T>&& batch )
{
    batch.insert( batch.end(), std::make_move_iterator( buffer.begin() ), std::make_move_iterator( buffer.end() ) );
    buffer.swap( batch );
}

} // namespace

namespace Logs
{

WebLogger& WebLogger::instance()
{
    static WebLogger instance;
    return instance;
}

Log WebLogger::makeLog_( const std::string& message, const spdlog::level::level_enum level ) const
{
    const auto now = std::chrono::system_clock::now();

    Log log;
    log.timestamp = std::format( "{:%FT%TZ}", now );
    log.logLevel = std::string( logLevels[level] );
    log.serviceName = ServiceName_;
    log.serviceVersion = ServiceVersion_;
    log.platform = MR::getOSNoSpaces();
    log.environment = Environment_;
    log.message = message;
    // Add metadata to custom fields
    log.customFields.caseId = CaseId_;
    return log;
}

void WebLogger::log( const std::string& message, spdlog::level::level_enum level )
{
    if ( !enabled_ || level < LogLevel_ )
        return;

    // masked as the sinks of the file and the console mask it (SensitiveLogger.h)
    auto log = makeLog_(
        message.find( '?' ) == std::string::npos ? message : Logs::Sensitive::maskUrlSecrets( message ), level );
    std::lock_guard<std::mutex> lock( mutex_ );
    buffer_.push_back( std::move( log ) );
    trim_();
}

void WebLogger::trim_()
{
    sKeepNewest( buffer_, dropped_ );
    sKeepNewest( bufferMetrics_, droppedMetrics_ );
}

void WebLogger::returnBatch( std::vector<Log>&& batch )
{
    std::lock_guard<std::mutex> lock( mutex_ );
    // turned off meanwhile: what it held is gone, and so is this
    if ( !enabled_ )
        return;
    sPutBefore( buffer_, std::move( batch ) );
    trim_();
}

void WebLogger::returnBatchMetric( std::vector<Metric>&& batch )
{
    std::lock_guard<std::mutex> lock( mutex_ );
    if ( !enabled_ )
        return;
    sPutBefore( bufferMetrics_, std::move( batch ) );
    trim_();
}

void WebLogger::metric( const std::string& name, float value )
{
    if ( !enabled_ )
        return;

    const auto now = std::chrono::system_clock::now();

    Metric metric;
    metric.timestamp = std::format( "{:%FT%TZ}", now );
    metric.serviceName = ServiceName_;
    metric.serviceVersion = ServiceVersion_;
    metric.platform = MR::getOSNoSpaces();
    metric.sessionId = CaseId_;
    metric.metricName = name;
    metric.metricValue = value;

    log( fmt::format( "Metric: name: {}, value: {:.2f}", metric.metricName, metric.metricValue ),
         spdlog::level::level_enum::info );

    std::lock_guard<std::mutex> lock( mutex_ );
    bufferMetrics_.push_back( metric );
    trim_();
}

void WebLogger::setEnabled( bool enabled )
{
    // under the lock: a batch not taken comes back from a worker
    std::lock_guard<std::mutex> lock( mutex_ );
    enabled_ = enabled;

    if ( !enabled_ )
    {
        buffer_.clear();
        bufferMetrics_.clear();
        dropped_ = 0;
        droppedMetrics_ = 0;
    }
}

std::vector<Log> WebLogger::extractBatch( int maxBatch, const size_t limit )
{
    if ( !enabled_ || LogLevel_ == spdlog::level::level_enum::off )
        return {};

    std::vector<Log> batch;
    size_t dropped = 0;
    size_t droppedMetrics = 0;
    {
        std::lock_guard<std::mutex> lock( mutex_ );
        if ( buffer_.size() < maxBatch )
            return {};

        batch = sTakeOldest( buffer_, limit );
        std::swap( dropped, dropped_ );
        std::swap( droppedMetrics, droppedMetrics_ );
    }
    // the gap is told where it is: before what was kept after it
    if ( dropped || droppedMetrics )
        batch.insert(
            batch.begin(),
            makeLog_(
                fmt::format(
                    "{} web log entries and {} metrics dropped: server did not take them and buffer was full", dropped,
                    droppedMetrics ),
                spdlog::level::level_enum::warn ) );

    return batch;
}

std::vector<Metric> WebLogger::extractBatchMetric( int maxBatch, const size_t limit )
{
    if ( !enabled_ )
        return {};

    std::vector<Metric> batch;

    {
        std::lock_guard<std::mutex> lock( mutex_ );
        if ( bufferMetrics_.size() < maxBatch )
            return {};

        batch = sTakeOldest( bufferMetrics_, limit );
    }

    return batch;
}

} // namespace Logs
