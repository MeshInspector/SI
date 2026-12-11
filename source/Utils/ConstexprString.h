#pragma once

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <stdexcept>
#include <string_view>

// This file allows you to use strings as template parameters.
// Example 1:
//     template <ConstexprString L> void foo() { std::cout << L.str << '\n'; }
//     foo<"123">();
// Example 2:
//     template <ConstexprString L> void foo( ConstexprStringParam<L> ) { std::cout << L.str << '\n'; }
//     foo( "123"_const );

namespace MLHelpers
{
template <std::size_t N>
struct ConstexprString
{
    char str[N]{};
    static constexpr std::size_t size = N - 1;
    constexpr ConstexprString() {}
    constexpr ConstexprString( const char ( &newStr )[N] )
    {
        if ( newStr[N - 1] != '\0' )
        {
            throw std::runtime_error( "string is not null terminated" );
        }
        std::copy_n( newStr, N, str );
    }

    [[nodiscard]] constexpr std::string_view view() const& { return std::string_view( str, size ); }
    [[nodiscard]] constexpr std::string_view view() const&& = delete;
};

template <std::size_t A, std::size_t B>
constexpr ConstexprString<A + B - 1> operator+( const ConstexprString<A>& a, const ConstexprString<B>& b )
{
    ConstexprString<A + B - 1> ret;
    std::copy_n( a.str, a.size, ret.str );
    std::copy_n( b.str, b.size, ret.str + a.size );
    return ret;
}

template <std::size_t A, std::size_t B>
constexpr ConstexprString<A + B - 1> operator+( const ConstexprString<A>& a, const char ( &b )[B] )
{
    return a + ConstexprString<B>( b );
}

template <std::size_t A, std::size_t B>
constexpr ConstexprString<A + B - 1> operator+( const char ( &a )[A], const ConstexprString<B>& b )
{
    return ConstexprString<A>( a ) + b;
}

template <ConstexprString L>
struct ConstexprStringParam
{
    static constexpr auto value = L;
};

template <ConstexprString L>
[[nodiscard]] ConstexprStringParam<L> operator""_const()
{
    return {};
}

} // namespace MLHelpers
