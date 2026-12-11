#pragma once
#include "exports.h"

#include "GeneralMacros.h"

#include "MRPch/MRFmt.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <charconv>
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

// Converts a string to a number. Throws on failure.
// No whitespace is allowed. No trailing junk is allowed.
template <typename T>
[[nodiscard]] T toNumber( std::string_view string )
{
    auto fail = [&]
    {
        throw std::runtime_error( fmt::format( "Can't parse `{}` as `{}`.", string, typeid( T ).name() ) );
    };

    if constexpr ( std::is_enum_v<T> )
    {
        for ( auto thisValue : magic_enum::enum_values<T>() )
        {
            if ( adl_getEnumeratorName( thisValue ) == string )
                return thisValue;
        }
        fail();
        return {}; // Unreachable.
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

        if ( std::any_of( string.begin(), string.end(), []( unsigned char ch ) { return std::isspace( ch ); } ) )
            fail();

        T ret{};
        char* end = nullptr;

        if constexpr ( std::is_same_v<T, float> )
            ret = std::strtof( &*string.begin(), &end );
        else if constexpr ( std::is_same_v<T, double> )
            ret = std::strtod( &*string.begin(), &end );
        else if constexpr ( std::is_same_v<T, long double> )
            ret = std::strtold( &*string.begin(), &end );
        else
            end = const_cast<char*>( std::from_chars( string.data(), string.data() + string.size(), ret ).ptr );

        if ( end != string.data() + string.size() )
            fail();
        return ret;
    }
}

} // namespace MLHelpers::Strings
