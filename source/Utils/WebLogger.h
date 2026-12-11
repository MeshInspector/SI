#pragma once
#include "exports.h"

#include "Reflection.h"

#include "MRPch/MRSpdlog.h"

#include <json/json.h>

#include <atomic>

namespace Logs
{

struct Log
{
    struct CustomFileds
    {
        std::string caseId;
        MLHELPERS_REFLECTED(("case.Id", caseId))
    };
    std::string serviceName;
    std::string serviceVersion;
    std::string platform;
    std::string timestamp;
    std::string logLevel;
    std::string environment;
    std::string message;
    CustomFileds customFields;
    MLHELPERS_REFLECTED((timestamp)(logLevel)(serviceName)(serviceVersion)(platform)(environment)(message)(customFields))
};

struct Metric
{
    struct CustomFileds
    {
        std::string field1; // todo: replace to real fields
        MLHELPERS_REFLECTED((field1))
    };
    std::string serviceName;
    std::string serviceVersion;
    std::string platform;
    std::string timestamp;
    std::string sessionId;
    std::string metricName;
    float metricValue;
    std::optional<CustomFileds> customFields;
    MLHELPERS_REFLECTED((serviceName)(serviceVersion)(timestamp)(sessionId)(platform)(metricName)(metricValue)(customFields))
};

class WebLogger
{
public:
    UTILS_API static WebLogger& instance();

    // Who the records say they came from. Told rather than asked, so that the logger owes nothing to
    // the layer that knows which application this is.
    UTILS_API static void setService( const std::string& name, const std::string& version )
    {
        ServiceName_ = name;
        ServiceVersion_ = version;
    }

    UTILS_API static void setLogLevel( spdlog::level::level_enum lvl ) { LogLevel_ = lvl; }
    UTILS_API static void setEnvironment( const std::string& env ) { Environment_ = env; }
    UTILS_API static void setCaseId( const std::string& caseId ) { CaseId_ = caseId; }
    UTILS_API void setEnabled( bool enabled );

    // The oldest @p limit entries once there are @p maxBatch or more, the rest left for the next batch
    UTILS_API std::vector<Log> extractBatch( int maxBatch, const size_t limit = SIZE_MAX );
    UTILS_API std::vector<Metric> extractBatchMetric( int maxBatch, const size_t limit = SIZE_MAX );
    // A batch the server did not take goes back before what came meanwhile, to be sent again
    UTILS_API void returnBatch( std::vector<Log>&& batch );
    UTILS_API void returnBatchMetric( std::vector<Metric>&& batch );
    UTILS_API void log( const std::string& message, spdlog::level::level_enum level );
    UTILS_API void metric( const std::string& name, float value );
private:
    Log makeLog_( const std::string& message, const spdlog::level::level_enum level ) const;
    // keeps the newest entries of a full buffer and counts the dropped ones; under mutex_
    void trim_();

    static inline std::string ServiceName_;
    static inline std::string ServiceVersion_;
    static inline std::string Environment_;
    static inline spdlog::level::level_enum LogLevel_ = spdlog::level::level_enum::info;
    static inline std::string CaseId_;

    std::atomic<bool> enabled_ = true; // read by log() without the lock
    std::mutex mutex_;

    std::vector<Log> buffer_;
    std::vector<Metric> bufferMetrics_;
    // dropped from a full buffer, told by the next batch
    size_t dropped_ = 0;
    size_t droppedMetrics_ = 0;
};

} // namespace Logs
