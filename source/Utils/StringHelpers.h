#pragma once
#include "exports.h"

#include "GeneralMacros.h"

#include "MRPch/MRFmt.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <charconv>
#include <optional>
#include <string>

// MLHELPERS_FMT need to be used over `fmt::format` to ensure format string validation during compile-time.
#define MLHELPERS_FMT( STR, ... ) fmt::format( STR __VA_OPT__(, ) __VA_ARGS__ )

namespace MLHelpers::Strings
{
// Replaces all occurences of `from` in `string` with `to`.
[[nodiscard]] UTILS_API std::string replace( std::string_view string, std::string_view from, std::string_view to );

// Adds `prefix` before each line of text `string`
[[nodiscard]] UTILS_API std::string addLinePrefix( std::string_view string, std::string_view prefix );

// Splits `string` with `ch`, and calls `func` for each substring, including the empty ones.
// `func` is `bool func( std::string_view [, bool last] )`.
// If `func` returns true, the whole function stops immediately and also returns true.
template <typename F>
    requires std::is_invocable_r_v<bool, F, std::string_view> || std::is_invocable_r_v<bool, F, std::string_view, bool>
bool split( std::string_view string, char ch, F&& func )
{
    std::string_view::iterator substringStart = string.begin();
    for ( auto it = string.begin(); it != string.end(); ++it )
    {
        if ( *it == ch )
        {
            if constexpr ( std::is_invocable_r_v<bool, F, std::string_view, bool> )
            {
                if ( bool( func( std::string_view( substringStart, it ), false ) ) )
                    return true;
            }
            else
            {
                if ( bool( func( std::string_view( substringStart, it ) ) ) )
                    return true;
            }
            substringStart = it + 1;
        }
    }

    if constexpr ( std::is_invocable_r_v<bool, F, std::string_view, bool> )
        return bool( func( std::string_view( substringStart, string.end() ), true ) );
    else
        return bool( func( std::string_view( substringStart, string.end() ) ) );
}

// Removes leading and trailing whitespace-only lines.
// Removes trailing whitespace.
// Removes common indentation from all lines, ignoring empty lines.
[[nodiscard]] UTILS_API std::string removeAllPadding( std::string_view string );

// Converts a enum constant to its string name.
// Can be overriden for customization purposes.
template <typename T>
std::string_view adl_getEnumeratorName( T value )
{
    return magic_enum::enum_name( value );
}

// Converts string to number, enum by its name; nullopt on failure. No whitespace, no trailing junk
template <typename T>
[[nodiscard]] std::optional<T> toNumber( std::string_view string )
{
    if constexpr ( std::is_enum_v<T> )
    {
        for ( auto thisValue : magic_enum::enum_values<T>() )
        {
            if ( adl_getEnumeratorName( thisValue ) == string )
                return thisValue;
        }
        return std::nullopt;
    }
    else
    {
        if constexpr ( std::is_same_v<T, bool> )
        {
            if ( string == "true" )
                return true;
            if ( string == "false" )
                return false;
            // Otherwise try to parse as an integer.
        }

        if ( string.empty() ||
             std::any_of( string.begin(), string.end(), []( unsigned char ch ) { return std::isspace( ch ); } ) )
            return std::nullopt;

        T ret{};
        if constexpr ( std::is_floating_point_v<T> )
        {
            // strto* read up to NUL, which a string_view need not have; from_chars of floats libc++ (macOS) lacks
            const std::string terminated( string );
            char* end = nullptr;
            if constexpr ( std::is_same_v<T, float> )
                ret = std::strtof( terminated.c_str(), &end );
            else if constexpr ( std::is_same_v<T, double> )
                ret = std::strtod( terminated.c_str(), &end );
            else
                ret = std::strtold( terminated.c_str(), &end );
            if ( end != terminated.c_str() + terminated.size() )
                return std::nullopt;
        }
        else
        {
            const auto [ptr, error] = std::from_chars( string.data(), string.data() + string.size(), ret );
            // out of range moves ptr to end and leaves value unset
            if ( error != std::errc{} || ptr != string.data() + string.size() )
                return std::nullopt;
        }
        return ret;
    }
}

} // namespace MLHelpers::Strings
