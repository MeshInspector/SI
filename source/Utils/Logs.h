#pragma once
#include "exports.h"
#include "WebLogger.h"

#include <numeric>

#ifndef _WIN32
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wreorder"
#endif
#include "MRPch/MRSpdlog.h"
#ifndef _WIN32
#pragma clang diagnostic pop
#endif

#include <MRPch/MRFmt.h>

namespace Logs
{

UTILS_API spdlog::level::level_enum getConsoleCurrentLevel();
UTILS_API void setupConsoleLogLevel( spdlog::level::level_enum minLevel );

// Flush the logger sinks (console + file). Use before a hard process exit that skips destructors.
UTILS_API void flush();

// True if a log message at the given level would currently be recorded by the console
// sink. Spdlog convention: lower numeric value = more verbose, so a message of level L
// is recorded iff L >= currentThreshold. Use this in front of expensive log-message
// preparation (heavy fmt::format, loops over data structures, etc.).
inline bool isLevelEnabled( spdlog::level::level_enum level )
{
    return level >= getConsoleCurrentLevel();
}

// Where message goes: console counts as file, web is log on server
enum class Target
{
    FileAndWeb,
    FileOnly,
};

template <typename... Args>
void info( const Target target, fmt::format_string<Args...> fmtStr, Args&&... args )
{
    if ( !isLevelEnabled( spdlog::level::level_enum::info ) )
        return;

    auto msg = fmt::format( fmtStr, std::forward<Args>( args )... );
    spdlog::info( "{}", msg );
    if ( target == Target::FileAndWeb )
        WebLogger::instance().log( msg, spdlog::level::level_enum::info );
}

template <typename... Args>
void info( fmt::format_string<Args...> fmtStr, Args&&... args )
{
    Logs::info( Target::FileAndWeb, fmtStr, std::forward<Args>( args )... );
}

template <typename... Args>
void warn( const Target target, fmt::format_string<Args...> fmtStr, Args&&... args )
{
    if ( !isLevelEnabled( spdlog::level::level_enum::warn ) )
        return;

    auto msg = fmt::format( fmtStr, std::forward<Args>( args )... );
    spdlog::warn( "{}", msg );
    if ( target == Target::FileAndWeb )
        WebLogger::instance().log( msg, spdlog::level::level_enum::warn );
}

template <typename... Args>
void warn( fmt::format_string<Args...> fmtStr, Args&&... args )
{
    Logs::warn( Target::FileAndWeb, fmtStr, std::forward<Args>( args )... );
}

template <typename... Args>
inline void error( fmt::format_string<Args...> fmtStr, Args&&... args )
{
    if ( !isLevelEnabled( spdlog::level::level_enum::err ) )
        return;

    auto msg = fmt::format( fmtStr, std::forward<Args>( args )... );
    spdlog::error( "{}", msg );
    WebLogger::instance().log( msg, spdlog::level::level_enum::err );
}

template <typename... Args>
void trace( fmt::format_string<Args...> fmtStr, Args&&... args )
{
    if ( !isLevelEnabled( spdlog::level::level_enum::trace ) )
        return;

    auto msg = fmt::format( fmtStr, std::forward<Args>( args )... );
    spdlog::trace( "{}", msg );
    WebLogger::instance().log( msg, spdlog::level::level_enum::trace );
}

template <typename... Args>
void debug( fmt::format_string<Args...> fmtStr, Args&&... args )
{
    if ( !isLevelEnabled( spdlog::level::level_enum::debug ) )
        return;

    auto msg = fmt::format( fmtStr, std::forward<Args>( args )... );
    spdlog::debug( "{}", msg );
    WebLogger::instance().log( msg, spdlog::level::level_enum::debug );
}

inline void metric( const std::string& name, const float value )
{
#ifdef VIEWER_ONLY
    (void)name;
    (void)value;
#else
    if ( isLevelEnabled( spdlog::level::level_enum::info ) )
        spdlog::info( fmt::format( "Metric: name: {}, value: {:.2f}", name, value ) );

    WebLogger::instance().metric( name, value );
#endif
}

} // namespace Logs
