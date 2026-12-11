#pragma once
#include "exports.h"

#include "ConstexprString.h"

#include <string_view>

// This file lets obtain type names as strings at compile-time.

namespace MLHelpers
{
namespace impl::MetaTypeNames
{
template <typename T>
constexpr const auto& rawTypeName()
{
#ifndef _MSC_VER
    return __PRETTY_FUNCTION__;
#else
    return __FUNCSIG__;
#endif
}

// Those prefixes are stripped from types if necessary.
inline constexpr std::string_view elaboratedPrefixes[] = { "enum ", "class ", "struct ", "union " };

struct RawTypeNameFormat
{
    std::size_t leadingJunk = 0, trailingJunk = 0;

    // Whether the type names are elaborated, i.e. contain prefixes like `class`, `struct`, etc.
    bool isElaborated = false;
};

inline static constexpr RawTypeNameFormat format = []
{
    constexpr std::string_view str = rawTypeName<int>();
    constexpr std::string_view pattern = "int";
    RawTypeNameFormat ret;
    ret.leadingJunk = str.find( pattern );
    if ( ret.leadingJunk == std::size_t( -1 ) )
        throw "Can't determine the type format."; // This stops the compilation, and never happens at runtime.
    ret.trailingJunk = str.size() - pattern.size() - ret.leadingJunk;
    ret.isElaborated = std::string_view( rawTypeName<RawTypeNameFormat>() ).find( "struct " ) != std::string_view::npos;
    return ret;
}();

// Edits `target` to remove all occurences of `pattern`.
constexpr void removeSubstrings( char* target, std::string_view pattern )
{
    std::size_t curPos = 0;
    std::size_t lastPos = 0;
    std::string_view targetView = target;
    targetView = { targetView.data(), targetView.size() + 1 }; // Include the null-terminator into the view.

    while ( ( curPos = targetView.find( pattern, lastPos ) ) != std::string::npos )
    {
        std::copy_n( targetView.begin() + lastPos, curPos - lastPos, target );
        target += curPos - lastPos;
        lastPos = curPos + pattern.size();
    }

    std::copy( targetView.begin() + lastPos, targetView.end(), target );
}

// Can't use a lambda instead of this because of what seems to be an MSVC bug.
template <typename T>
constexpr auto typeNameConstString()
{
    // The length of the type name, after removing the leading and trailing junk.
    // Includes the null-terminator.
    constexpr std::size_t originalLen = sizeof impl::MetaTypeNames::rawTypeName<T>() -
        impl::MetaTypeNames::format.leadingJunk - impl::MetaTypeNames::format.trailingJunk;

    // The type name.
    constexpr ConstexprString<originalLen> originalName = []
    {
        ConstexprString<originalLen> ret{};
        std::copy_n(
            impl::MetaTypeNames::rawTypeName<T>() + impl::MetaTypeNames::format.leadingJunk, originalLen - 1, ret.str );
        return ret;
    }();

    // If needed, remove "elaborated" prefixes, such as `class`, `struct`, etc.
    if constexpr ( !impl::MetaTypeNames::format.isElaborated )
    {
        // This compiler doesn't produce elaborated type names, return the name as is.
        return originalName;
    }
    else
    {
        // Remove the prefixes.

        // The copy of `originalName`, with prefixes removed.
        // Includes a null-terminator, and possibly junk at the end.
        constexpr ConstexprString<originalLen> nameUntrimmed = [&]
        {
            ConstexprString<originalLen> ret = originalName;
            // Note that we don't check for word boundaries before the prefixes.
            // It shouldn't matter.
            for ( std::string_view prefix : impl::MetaTypeNames::elaboratedPrefixes )
                impl::MetaTypeNames::removeSubstrings( ret.str, prefix );
            return ret;
        }();

        // Remove junk from the end of `nameUntrimmed`.
        constexpr std::size_t nameLen = std::string_view( nameUntrimmed.str ).size() + 1;
        ConstexprString<nameLen> name{};
        std::copy_n( nameUntrimmed.str, nameLen, name.str );

        return name;
    }
}
} // namespace impl::MetaTypeNames

// Normally you don't want to use this. Use `typeName()` instead.
// Returns the type name as a `ConstexprString`.
template <typename T>
constexpr auto typeNameConstString = impl::MetaTypeNames::typeNameConstString<T>();

// -- Static type names --

// Returns the type name as a `std::array<char, N>`, null-terminated.
// If you don't need the name at compile-time, prefer the functions `typeName()` defined below.
// This should've been `consteval`, but MSVC support for this keyword is a bit buggy.
// NOTE: Those names are compiler-dependent.

// Returns the name of the type `T`.
// Note that the type name is COMPILER-DEPENDENT in all but the simplest cases,
// see https://github.com/llvm/llvm-project/issues/61382
// `dynamicTypeName` isn't affected by this issue, use it if you need stable names.
template <typename T>
[[nodiscard]] constexpr std::string_view typeName()
{
    return typeNameConstString<T>.view();
}

// Returns the name of the type `T`.
// NOTE: Those names are compiler-dependent.
template <typename T>
[[nodiscard]] constexpr std::string_view typeName( const T& )
{
    return (typeName<T>)();
}

// -- Dynamic type names --

namespace impl::MetaTypeNames
{
// Processes a name returned by `typeid(T).name()`, to hopefully make it more portable.
// Demangles it on platforms that output mangled names otherwise.
[[nodiscard]] UTILS_API std::string processTypeidName( const char* name );
} // namespace impl::MetaTypeNames

// Calls `typeid(T).name()` and processes the string it returns. Demangles it if necessary, etc.
// If the type is not polymorphic, prefer `typeName<T>()`.
template <typename T>
[[nodiscard]] const std::string& dynamicTypeName()
{
    static const std::string ret = impl::MetaTypeNames::processTypeidName( typeid( T ).name() );
    return ret;
}

// Calls `typeid(T).name()` and processes the string it returns. Demangles it if necessary, etc.
// If the type is not polymorphic, prefer `typeName<T>()`.
template <typename T>
[[nodiscard]] std::string dynamicTypeName( const T& object )
{
    // Note: Can't cache this into a `static` variable.
    return impl::MetaTypeNames::processTypeidName( typeid( object ).name() );
}

} // namespace MLHelpers
