#include "Logs.h"
#include "SensitiveLogger.h"
#include <MRMesh/MRLog.h>

#pragma warning( push )
#pragma warning( disable : 4251 4275 ) // spdlog exports classes built on ones it does not, as in MRSpdlog.h
#include <spdlog/pattern_formatter.h>
#pragma warning( pop )

#ifdef _WIN32
#include <spdlog/sinks/msvc_sink.h>
#endif

namespace
{
#ifdef NDEBUG
auto CURRENT_LEVEL = spdlog::level::info;
#else
auto CURRENT_LEVEL = spdlog::level::trace;
#endif

// MR::WebRequest writes whole urls of its requests to log, presigned urls of S3 with their credentials among them
class UrlSecretsFormatter : public spdlog::formatter
{
public:
    void format( const spdlog::details::log_msg& msg, spdlog::memory_buf_t& dest ) override
    {
        const std::string_view payload( msg.payload.data(), msg.payload.size() );
        if ( payload.find( '?' ) == std::string_view::npos )
        {
            pattern_.format( msg, dest );
            return;
        }
        const std::string masked = Logs::Sensitive::maskUrlSecrets( payload );
        auto maskedMsg = msg;
        maskedMsg.payload = masked;
        pattern_.format( maskedMsg, dest );
        // the color sink reads where the level stands from the message it passed
        msg.color_range_start = maskedMsg.color_range_start;
        msg.color_range_end = maskedMsg.color_range_end;
    }

    std::unique_ptr<spdlog::formatter> clone() const override { return std::make_unique<UrlSecretsFormatter>(); }
private:
    spdlog::pattern_formatter pattern_{ MR::Logger::instance().getDefaultPattern() };
};
} // namespace

namespace Logs
{

void setupConsoleLogLevel( spdlog::level::level_enum minLevel )
{
    CURRENT_LEVEL = minLevel;

    auto logger = MR::Logger::instance().getSpdLogger();
    logger->set_level( minLevel );
    // update file on each msg
    logger->flush_on( minLevel );
    auto sinks = logger->sinks();

    for ( auto sink : sinks )
    {
        if ( auto console_sink = std::dynamic_pointer_cast<spdlog::sinks::stdout_color_sink_mt>( sink ) )
        {
            console_sink->set_level( minLevel );
        }
        else if ( auto file_sink = std::dynamic_pointer_cast<spdlog::sinks::rotating_file_sink_mt>( sink ) )
        {
            file_sink->set_level( minLevel );
        }
#ifdef _WIN32
        // Visual Studio Output window receives messages via OutputDebugString from this sink.
        // Without updating its level here, "LogLevel": "trace" in config has no effect on
        // the VS Output pane in Release builds.
        else if ( auto msvc_sink = std::dynamic_pointer_cast<spdlog::sinks::msvc_sink_mt>( sink ) )
        {
            msvc_sink->set_level( minLevel );
        }
#endif
        else
        {
            continue;
        }
        sink->set_formatter( std::make_unique<UrlSecretsFormatter>() );
    }
}

spdlog::level::level_enum getConsoleCurrentLevel()
{
    return CURRENT_LEVEL;
}

void flush()
{
    if ( auto logger = MR::Logger::instance().getSpdLogger() )
        logger->flush();
}

} // namespace Logs
