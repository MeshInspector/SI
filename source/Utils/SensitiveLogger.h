#pragma once
#include "exports.h"

#include "Logs.h"

#include <memory>
#include <string>
#include <string_view>

namespace Logs::Sensitive
{

// What may be written to log of `text`: secrets - tokens, passwords, signatures of urls - and who patient and
// doctor are replaced by _MASKED_, in json, in json escaped once and in query of url
UTILS_API std::string sanitize( std::string_view text );

// Only the secrets in query of url: what every line of log goes through, those of MeshLib too
UTILS_API std::string maskUrlSecrets( std::string_view text );

// The formatter of the sinks of the log: the default pattern of MeshLib, with maskUrlSecrets on every line. MeshLib
// writes to spdlog directly - MR::WebRequest, in wasm, the whole urls of its requests - so the sinks are where to catch
// them
UTILS_API std::unique_ptr<spdlog::formatter> makeUrlSecretsFormatter();

// The same levels as Logs has, with message passed through sanitize. Nothing is formatted or masked for a level
// that is off: a dump of response is megabytes, and masking it is a dozen passes over them

template <typename... Args>
void info( const Target target, fmt::format_string<Args...> fmtStr, Args&&... args )
{
    if ( !Logs::isLevelEnabled( spdlog::level::level_enum::info ) )
        return;
    auto raw = fmt::format( fmtStr, std::forward<Args>( args )... );
    Logs::info( target, "{}", sanitize( raw ) );
}

template <typename... Args>
void info( fmt::format_string<Args...> fmtStr, Args&&... args )
{
    Sensitive::info( Target::FileAndWeb, fmtStr, std::forward<Args>( args )... );
}

template <typename... Args>
void warn( const Target target, fmt::format_string<Args...> fmtStr, Args&&... args )
{
    if ( !Logs::isLevelEnabled( spdlog::level::level_enum::warn ) )
        return;
    auto raw = fmt::format( fmtStr, std::forward<Args>( args )... );
    Logs::warn( target, "{}", sanitize( raw ) );
}

template <typename... Args>
void warn( fmt::format_string<Args...> fmtStr, Args&&... args )
{
    Sensitive::warn( Target::FileAndWeb, fmtStr, std::forward<Args>( args )... );
}

template <typename... Args>
void error( fmt::format_string<Args...> fmtStr, Args&&... args )
{
    if ( !Logs::isLevelEnabled( spdlog::level::level_enum::err ) )
        return;
    auto raw = fmt::format( fmtStr, std::forward<Args>( args )... );
    Logs::error( "{}", sanitize( raw ) );
}

template <typename... Args>
void debug( fmt::format_string<Args...> fmtStr, Args&&... args )
{
    if ( !Logs::isLevelEnabled( spdlog::level::level_enum::debug ) )
        return;
    auto raw = fmt::format( fmtStr, std::forward<Args>( args )... );
    Logs::debug( "{}", sanitize( raw ) );
}

template <typename... Args>
void trace( fmt::format_string<Args...> fmtStr, Args&&... args )
{
    if ( !Logs::isLevelEnabled( spdlog::level::level_enum::trace ) )
        return;
    auto raw = fmt::format( fmtStr, std::forward<Args>( args )... );
    Logs::trace( "{}", sanitize( raw ) );
}

} // namespace Logs::Sensitive
