#include "Logs.h"
#include "SensitiveLogger.h"
#include <MRMesh/MRLog.h>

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
        // the sinks of the logger as they are now: one added later, and the lines written before, go unmasked
        sink->set_formatter( Sensitive::makeUrlSecretsFormatter() );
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
