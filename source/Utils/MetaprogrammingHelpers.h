#pragma once

#include <ctype.h>

#include <algorithm>
#include <any>
#include <array>
#include <cassert>
#include <cfloat>
#include <charconv>
#include <chrono>
#include <cmath>
#include <codecvt>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iomanip>
#include <iostream>
#include <istream>
#include <iterator>
#include <limits>
#include <list>
#include <locale>
#include <map>
#include <memory>
#include <mutex>
#include <ostream>
#include <queue>
#include <set>
#include <shared_mutex>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <typeindex>
#include <typeinfo>
#include <utility>
#include <variant>
#include <vector>
#include <version>

// Various metaprogramming helpers.

namespace MLHelpers
{
/*! \brief Class that can be cast to any type
 *
 *   Designed for using in decltype( std::declval< ... constructions
 */
class Any
{
public:
    template <class T>
    operator T() const;
};

// An always false template variable. Good for putting into `static_assert`s.
template <typename, typename...>
inline constexpr bool alwaysFalse = false;

// For tag dispatch.
template <typename T>
struct Tag
{
    using type = T;
};
template <auto V>
struct ValueTag
{
    static constexpr auto value = V;
};

// A type list.
template <typename... P>
struct TypeList
{
    static constexpr std::size_t size = sizeof...( P );
    template <template <typename...> typename T>
    using apply = T<P...>;
    template <typename... Q>
    using pushFront = TypeList<Q..., P...>;
    template <typename... Q>
    using pushBack = TypeList<P..., Q...>;
};

// Returns I-th type list element.
namespace impl::Meta
{
template <std::size_t I, typename T>
struct TypeListElem
{};
template <typename T, typename... P>
struct TypeListElem<0, TypeList<T, P...>>
{
    using type = T;
};
template <std::size_t I, typename T, typename... P>
struct TypeListElem<I, TypeList<T, P...>>
{
    using type = typename TypeListElem<I - 1, TypeList<P...>>::type;
};
} // namespace impl::Meta
template <std::size_t I, typename T>
using TypeListElem = typename impl::Meta::TypeListElem<I, T>::type;

// The classical lambda overloader.
// Usage: `overload{ [](...){...}, [](...){...}, ... }`
template <typename... P>
struct overload : P...
{
    using P::operator()...;
};
template <typename... P>
overload( P... ) -> overload<P...>;

// Concatenates multiple type lists.
namespace impl::Meta
{
template <typename... P>
struct TypeListCat
{};
template <>
struct TypeListCat<>
{
    using type = TypeList<>;
};
template <typename... A>
struct TypeListCat<TypeList<A...>>
{
    using type = TypeList<A...>;
}; // Using a parameter pack here to reject non-lists.
template <typename... A, typename... B>
struct TypeListCat<TypeList<A...>, TypeList<B...>>
{
    using type = TypeList<A..., B...>;
};
template <typename A, typename... P>
struct TypeListCat<A, P...>
{
    using type = typename TypeListCat<A, typename TypeListCat<P...>::type>::type;
};
} // namespace impl::Meta

template <typename... P>
using TypeListCat = typename impl::Meta::TypeListCat<P...>::type;

// Wraps a value of type `T`. Copying and moving it will be a no-op.
template <typename T>
struct NoOpCopy
{
    T value{};
    constexpr NoOpCopy() {}
    constexpr NoOpCopy( const T& value ) : value( value ) {}
    constexpr NoOpCopy( T&& value ) : value( std::move( value ) ) {}
    constexpr NoOpCopy( const NoOpCopy& ) {}
    constexpr NoOpCopy& operator=( const NoOpCopy& ) { return *this; }
    ~NoOpCopy() {}
};

// Compile-time switch statement.
// Usage: `constSwitch<VALUE>( constCase<CASE_VALUE_1>( RESULT_1 ),
//                             constCase<CASE_VALUE_2>( RESULT_2 ),
//                             constDefault( DEFAULT_RESULT ) )`.
// The default branch is optional, and it doesn't have to be the last one.
// Types of the `RESULT_*`s can be different, that's the whole point.

namespace impl::Meta
{
template <auto, typename T>
struct ConstCaseHelper
{
    T&& value;
};
template <typename T>
struct ConstDefaultHelper
{
    T&& value;
};

template <typename>
struct IsDefaultBranch : std::false_type
{};
template <typename T>
struct IsDefaultBranch<ConstDefaultHelper<T>> : std::true_type
{};

template <typename>
struct ConstCaseCondValue
{};
template <auto Value, typename T>
struct ConstCaseCondValue<ConstCaseHelper<Value, T>>
{
    inline static constexpr auto value = Value;
};

// Always returns false for the default branch.
template <auto TargetValue, typename T>
constexpr bool branchMatches()
{
    if constexpr ( IsDefaultBranch<T>::value )
        return false;
    else
        return ConstCaseCondValue<T>::value == TargetValue;
}

template <typename>
struct BranchResultType
{};
template <auto Value, typename T>
struct BranchResultType<ConstCaseHelper<Value, T>>
{
    using type = T;
};
template <typename T>
struct BranchResultType<ConstDefaultHelper<T>>
{
    using type = T;
};

template <auto Value, typename T>
constexpr T&& branchResult( const ConstCaseHelper<Value, T>& branch )
{
    return std::forward<T>( branch.value );
}
template <typename T>
constexpr T&& branchResult( const ConstDefaultHelper<T>& branch )
{
    return std::forward<T>( branch.value );
}
} // namespace impl::Meta

template <auto Value, typename T>
[[nodiscard]] constexpr impl::Meta::ConstCaseHelper<Value, T> constCase( T&& value )
{
    return { std::forward<T>( value ) };
}
template <typename T>
[[nodiscard]] constexpr impl::Meta::ConstDefaultHelper<T> constDefault( T&& value )
{
    return { std::forward<T>( value ) };
}
template <auto TargetValue, typename... P>
[[nodiscard]] constexpr decltype( auto ) constSwitch( const P&... branches )
{
    static_assert( ( impl::Meta::IsDefaultBranch<P>::value + ... + 0 ) <= 1, "Too many default branches." );

    constexpr int resultIndex = []
    {
        int tmp = -1;

        // Find the default branch, if it's there.
        int i = 0;
        ( ( impl::Meta::IsDefaultBranch<P>::value ? void( tmp = i ) : void(), i++ ), ... );

        // Find the matching non-default branch, if any.
        i = 0;
        ( ( impl::Meta::branchMatches<TargetValue, P>() ? void( tmp = i ) : void(), i++ ), ... );

        return tmp;
    }();
    static_assert( resultIndex != -1, "`constSwitch` has no default branch, and no branch matches." );

    auto ret = std::get<resultIndex>(
        std::tuple<typename impl::Meta::BranchResultType<P>::type...>( impl::Meta::branchResult( branches )... ) );
    if constexpr ( std::is_reference_v<decltype( ret )> )
        return decltype( ret )( ret );
    else
        return ret;
}

// A portable replacement for `std::void_t`, which is still broken in Clang (I think).

namespace impl::Meta
{
template <typename T, typename...>
struct dependentTypeLow
{
    using type = T;
};
} // namespace impl::Meta
template <typename T, typename... P>
using dependentType = typename impl::Meta::dependentTypeLow<T, P...>::type;
template <typename... P>
using voidType = typename impl::Meta::dependentTypeLow<void, P...>::type;

// A replacement for `std::experimental::is_detected`.
// Example:
//     template <typename T> using detect_c_str = std::declval<T&>().c_str();
//     static_assert( isDetected<detect_c_str, std::string> == true );
//     static_assert( isDetected<detect_c_str, std::vector<int>> == false );

namespace impl::Meta
{
template <typename Void, template <typename...> typename T, typename... P>
struct isDetected : std::false_type
{};
template <template <typename...> typename T, typename... P>
struct isDetected<voidType<T<P...>>, T, P...> : std::true_type
{};
} // namespace impl::Meta

template <template <typename...> typename A, typename... B>
inline constexpr bool isDetected = impl::Meta::isDetected<void, A, B...>::value;

// A compile-time for loop.
// Usage:
//     constexprFor<42>( []( auto index ){ constexpr int i = index.value; /*do something with `i`*/ } );
// If your lambda returns bool instead of void, returning true will break from the loop, and `constexprFor` will return
// true. Otherwise it will return false. If the lambda returns void, it's equivalent to returning false.

template <typename T, T... I, typename F>
constexpr bool constexprForEach( F&& func, std::integer_sequence<T, I...> )
{
    if constexpr ( sizeof...( I ) == 0 )
    {
        (void)func;
        return false;
    }
    else if constexpr ( std::is_same_v<decltype( func( std::integral_constant<T, 0>{} ) ), void> )
    {
        ( void( func( std::integral_constant<T, I>{} ) ), ... );
        return false;
    }
    else
    {
        return ( bool( func( std::integral_constant<T, I>{} ) ) || ... );
    }
}

template <auto N, typename F>
constexpr bool constexprFor( F&& func )
{
    return MLHelpers::constexprForEach(
        std::forward<F>( func ),
        std::make_integer_sequence<decltype( N ), N>{} ); // The qualified call prevents unwanted ADL.
}

// An empty class with a constructor that accepts any parameters.
// Unused template parameter pack is added for convenience.

template <typename... T>
struct SinkType
{
    constexpr SinkType() {}

    template <typename... P>
    constexpr SinkType( P&&... )
    {}
};

// Check if a static cast is possible.
template <typename A, typename B>
concept staticCastable = requires { static_cast<B>( std::declval<A>() ); };
// Check if a dynamic cast is possible.
template <typename A, typename B>
concept dynamicCastable = requires { dynamic_cast<B>( std::declval<A>() ); };
// Check if either a static cast or a dynamic cast is possible.
template <typename A, typename B>
concept staticOrDynamicCastable = staticCastable<A, B> || dynamicCastable<A, B>;

// A function that performs a `static_cast`, or, if it's not possible, a `dynamic_cast`.

template <typename T, typename U>
    requires staticCastable<U, T> || dynamicCastable<U, T>
[[nodiscard]] T staticOrDynamicCast( U&& value )
{
    if constexpr ( staticCastable<U, T> )
        return static_cast<T>( std::forward<U>( value ) );
    else
        return dynamic_cast<T>( std::forward<U>( value ) );
}

// Concept `specializationOf<Type, Template>` returns true if `Type` is `Template<P...>`, where `P...` are some types.

namespace impl::Meta
{
template <typename T, template <typename...> typename U>
struct specializationOf : std::false_type
{};
template <template <typename...> typename U, typename... P>
struct specializationOf<U<P...>, U> : std::true_type
{};
} // namespace impl::Meta

template <typename T, template <typename...> typename U>
concept specializationOf = impl::Meta::specializationOf<T, U>::value;

// Prevents some of the template parameters from being specified manually.
// Example:
//     template <typename T, Deduce..., typename U> T MyCast(U source)
// Here, you can specify `T`, but not `U`.

namespace impl::Meta
{
struct DeduceHelper
{
protected:
    DeduceHelper() {}
};
} // namespace impl::Meta
using Deduce = impl::Meta::DeduceHelper&;

// Checks if `T` is same as any of the `P...`.

template <typename T, typename... P>
concept sameAsOneOf = ( std::same_as<T, P> || ... );

// Given `T C::*`, returns `T`.

namespace impl
{
template <typename T>
struct MemPtrHelper
{
    using type = T;
    using owner = void;
};
template <typename T, typename C>
struct MemPtrHelper<T C::*>
{
    using type = T;
    using owner = C;
};
} // namespace impl
template <typename T>
using RemoveMemPtr = typename impl::MemPtrHelper<T>::type;
template <typename T>
using MemPtrClass = typename impl::MemPtrHelper<T>::owner;

// A type trait to analyze function types.
// All macros below are temporary and are undefined in this file.

// Inspects a function type.
// C-style variadic functions are intentionally not supported.
template <typename T>
struct FuncTypeTraits
{};
#define MLHELPERS_MAKE_FUNC_TRAIT0( c, v, isNe, ne, ref, qual ) \
    template <typename R, typename... P> \
    struct FuncTypeTraits<R( P... ) c v ref ne> \
    { \
        using ret = R; /* return type */ \
        using params = TypeList<P...>; /* params */ \
        template <typename T> \
        using qualifiers = T c v ref; /* copies cvref-qualifiers to T */ \
        template <typename T> \
        using qualifiersFixed = T qual; /* same, but adds `&` if no ref-qualifier */ \
        static constexpr bool isNoexcept = isNe; \
    };
#define MLHELPERS_MAKE_FUNC_TRAIT1( c, v, isNe, ne ) \
    MLHELPERS_MAKE_FUNC_TRAIT0( c, v, isNe, ne, , c v& ) \
    MLHELPERS_MAKE_FUNC_TRAIT0( c, v, isNe, ne, &, c v& ) \
    MLHELPERS_MAKE_FUNC_TRAIT0( c, v, isNe, ne, &&, c v&& )
#define MLHELPERS_MAKE_FUNC_TRAIT2( c, v ) \
    MLHELPERS_MAKE_FUNC_TRAIT1( c, v, false, ) \
    MLHELPERS_MAKE_FUNC_TRAIT1( c, v, true, noexcept )
#define MLHELPERS_MAKE_FUNC_TRAIT3( c ) \
    MLHELPERS_MAKE_FUNC_TRAIT2( c, ) \
    MLHELPERS_MAKE_FUNC_TRAIT2( c, volatile )
MLHELPERS_MAKE_FUNC_TRAIT3()
MLHELPERS_MAKE_FUNC_TRAIT3( const )
#undef MLHELPERS_MAKE_FUNC_TRAIT0
#undef MLHELPERS_MAKE_FUNC_TRAIT1
#undef MLHELPERS_MAKE_FUNC_TRAIT2
#undef MLHELPERS_MAKE_FUNC_TRAIT3

namespace impl
{
template <typename T>
struct InvocableTraitsHelper
{};
template <typename T>
    requires std::is_function_v<std::remove_pointer_t<T>>
struct InvocableTraitsHelper<T> : FuncTypeTraits<std::remove_pointer_t<T>>
{
    // Calling a function pointer doesn't modify the pointer, so...
    template <typename U>
    using qualifiers = const U;
    template <typename U>
    using qualifiersFixed = const U&;
};
template <typename T>
    requires requires { &T::operator(); }
struct InvocableTraitsHelper<T> : FuncTypeTraits<RemoveMemPtr<decltype( &T::operator() )>>
{};
template <typename T, typename C>
struct InvocableTraitsHelper<T C::*> : FuncTypeTraits<T>
{
    using params =
        typename FuncTypeTraits<T>::params::template pushFront<typename FuncTypeTraits<T>::template qualifiersFixed<C>>;

    template <typename U>
    using qualifiers = const U;
    template <typename U>
    using qualifiersFixed = const U&;
};
} // namespace impl

// Same as `FuncTypeTraits<T>`, but additionally supports any (hopefully) invocable object.
template <typename T>
using InvocableTraits = impl::InvocableTraitsHelper<std::remove_cvref_t<T>>;

namespace impl::Meta
{
// clang-format off
template <typename A, typename B> struct CopyCvQualifiers
{
    using type = B;
};
template <typename A, typename B> struct CopyCvQualifiers<const          A, B>
{
    using type = const          B;
};
template <typename A, typename B> struct CopyCvQualifiers<      volatile A, B>
{
    using type = volatile B;
};
template <typename A, typename B> struct CopyCvQualifiers<const volatile A, B>
{
    using type = const volatile B;
};

template <typename A, typename B> struct CopyCvrefQualifiers
{
    using type = typename CopyCvQualifiers<A, B>::type;
};
template <typename A, typename B> struct CopyCvrefQualifiers<A&, B>
{
    using type = typename CopyCvQualifiers<A, B>::type&;
};
template <typename A, typename B> struct CopyCvrefQualifiers<A&&, B>
{
    using type = typename CopyCvQualifiers<A, B>::type&&;
};
// clang-format on
} // namespace impl::Meta

template <typename A, typename B>
using CopyCvQualifiers = typename impl::Meta::CopyCvQualifiers<A, B>::type;
template <typename A, typename B>
using CopyCvrefQualifiers = typename impl::Meta::CopyCvrefQualifiers<A, B>::type;

template <typename T>
concept TupleLike = requires {
    // Please don't add more requirements here, such as for `get()`.
    std::tuple_size<T>::value; // Note that `std::tuple_size_v<T>;` doesn't work, since it's not SFINAE-friendly.
};

// Comparing member variable pointers:

struct CompareThreeWaySupportingMemberVarPtrs
{
    // This is not a template to mimic `std::compare_three_way`.

    using is_transparent = void;

    template <typename A, typename B>
        requires( std::is_same_v<A, B> && std::is_member_object_pointer_v<A> ) || std::three_way_comparable_with<A, B>
    auto operator()( const A& a, const B& b ) const
    {
        if constexpr ( std::is_same_v<A, B> && std::is_member_object_pointer_v<A> )
        {
            auto pa = reinterpret_cast<const char*>( &a );
            auto pb = reinterpret_cast<const char*>( &b );

            // Once we start using libc++ 17+, the following loop can be shortened to:
            // return std::lexicographical_compare_three_way( pa, pa + sizeof( A ), pb, pb + sizeof( A ) );
            for ( std::size_t i = 0; i < sizeof( A ); i++ )
            {
                if ( auto d = pa[i] <=> pb[i]; d != 0 )
                    return d;
            }
            return std::strong_ordering::equal;
        }
        else
        {
            return a <=> b;
        }
    }
};

struct IsEqualSupportingMemberVarPtrs
{
    using is_transparent = void;

    template <typename A, typename B>
        requires( std::is_same_v<A, B> && std::is_member_object_pointer_v<A> ) || std::equality_comparable_with<A, B>
    bool operator()( const A& a, const B& b ) const
    {
        if constexpr ( std::is_same_v<A, B> && std::is_member_object_pointer_v<A> )
            return CompareThreeWaySupportingMemberVarPtrs{}( a, b ) == 0;
        else
            return a == b;
    }
};

struct LessSupportingMemberVarPtrs
{
    using is_transparent = void;

    template <typename A, typename B>
        requires( std::is_same_v<A, B> && std::is_member_object_pointer_v<A> ) || std::totally_ordered_with<A, B>
    bool operator()( const A& a, const B& b ) const
    {
        if constexpr ( std::is_same_v<A, B> && std::is_member_object_pointer_v<A> )
            return CompareThreeWaySupportingMemberVarPtrs{}( a, b ) < 0;
        else
            return a < b;
    }
};

struct GreaterSupportingMemberVarPtr
{
    using is_transparent = void;

    template <typename A, typename B>
        requires( std::is_same_v<A, B> && std::is_member_object_pointer_v<A> ) || std::totally_ordered_with<A, B>
    bool operator()( const A& a, const B& b ) const
    {
        if constexpr ( std::is_same_v<A, B> && std::is_member_object_pointer_v<A> )
            return CompareThreeWaySupportingMemberVarPtrs{}( a, b ) > 0;
        else
            return a > b;
    }
};

// `ComparableAny` - a wrapper for `std::any` that can compare its elements.

template <typename CompEq, typename CompThreeWay>
class BasicComparableAny
{
    std::any any;
    std::partial_ordering ( *compare )( const std::any& a, const std::any& b, bool onlyEquality ) = nullptr;
public:
    constexpr BasicComparableAny() {}

    template <typename T>
        requires( !std::is_same_v<std::remove_cvref_t<T>, BasicComparableAny> &&
                  std::is_same_v<
                      bool,
                      std::invoke_result_t<
                          const CompEq&, const std::remove_cvref_t<T>&, const std::remove_cvref_t<T>&>> &&
                  std::convertible_to<
                      std::invoke_result_t<
                          const CompThreeWay&, const std::remove_cvref_t<T>&, const std::remove_cvref_t<T>&>,
                      std::partial_ordering> )
    constexpr BasicComparableAny( T&& value )
      : any( std::move( value ) ),
        compare(
            []( const std::any& a, const std::any& b, bool onlyEquality ) -> std::partial_ordering
            {
                using type = std::remove_cvref_t<T>;
                if ( onlyEquality )
                    return CompEq{}( std::any_cast<const type&>( a ), std::any_cast<const type&>( b ) )
                        ? std::partial_ordering::equivalent
                        : std::partial_ordering::unordered;
                else
                    return CompThreeWay{}( std::any_cast<const type&>( a ), std::any_cast<const type&>( b ) );
            } )
    {}

    // Note the wonky template.
    // Otherwise we get weird errors due to our implicit constructor accepting anything,
    // when this operator is imported by ADL e.g. for iterators of standard containers
    // using `BasicComparableAny` as elements.
    // In our code this only happened in MSVC, but with minor code modifications
    // it can be reproduced on GCC and Clang too.
    template <std::same_as<BasicComparableAny> T>
    friend bool operator==( const T& a, const T& b )
    {
        std::type_index ta = a.any.type();
        std::type_index tb = b.any.type();

        if ( ta != tb )
            return false;

        return a.compare( a.any, b.any, true ) == 0;
    }

    template <std::same_as<BasicComparableAny> T>
    friend std::partial_ordering operator<=>( const T& a, const T& b )
    {
        std::type_index ta = a.any.type();
        std::type_index tb = b.any.type();

        if ( ta != tb )
            return std::compare_partial_order_fallback( ta, tb );

        return a.compare( a.any, b.any, false );
    }

    constexpr const std::any& value() const { return any; }
};

using ComparableAny = BasicComparableAny<IsEqualSupportingMemberVarPtrs, CompareThreeWaySupportingMemberVarPtrs>;

} // namespace MLHelpers
