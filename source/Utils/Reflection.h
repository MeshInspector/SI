#pragma once

#include "FatalErrors.h"
#include "GeneralMacros.h"
#include "ReflectedStructuresCompositeTraits.h"
#include "StatefulMetaprogrammingHelpers.h"
#include "StringHelpers.h"
#include "TypeNamesConstexprString.h"

#include <tuple>
// Those functions let you enumerate class members, as long as you add the macro `MLHELPERS_REFLECTED` to it.

namespace MLHelpers::Reflection
{
namespace impl
{
// Dummy ADL targets.
[[maybe_unused]] static constexpr void adl_reflSelfType()
{}
template <typename>
[[maybe_unused]] static constexpr void _reflBaseHelper( void* )
{}

// The helpers are wrapped in a structure because we need to `friend` all of them.
struct Helper
{
    Helper() = delete;
    ~Helper() = delete;

    // Determining self type.
    template <typename T>
    struct SelfTypeReader
    {
        friend constexpr auto adl_reflSelfType( SelfTypeReader<T> );
    };
    template <typename T, typename U>
    struct SelfTypeWriter
    {
        friend constexpr auto adl_reflSelfType( SelfTypeReader<T> ) { return U{}; }
    };
    template <typename T>
    using SelfType = std::remove_pointer_t<decltype( adl_reflSelfType( SelfTypeReader<T>{} ) )>;

    // Determining bases.
    template <typename>
    struct BasesStatefulTag
    {};
    template <typename T>
    using BasesAndSelf =
        decltype( _reflBaseHelper<T>( (T*)nullptr ), StatefulMeta::List::Elems<BasesStatefulTag<T>>{} );

    // Member count.
    template <typename T>
    struct memberCount
    {};

    template <typename T>
        requires requires { T::_reflMemberNames; }
    struct memberCount<T> : std::integral_constant<std::size_t, T::_reflMemberNames.size()>
    {};

    template <typename T>
    static constexpr auto memberNamesArray()
    {
        return T::_reflMemberNames;
    }

    template <typename T>
    static constexpr auto memberPointersTuple()
    {
        return T::_reflMemberPointers.template operator()<std::tuple>();
    }
};

// Given `T C::*`, returns `C`.
template <typename T>
struct MemPtrOwner
{};
template <typename T, typename C>
struct MemPtrOwner<T C::*>
{
    using type = C;
};
} // namespace impl

// Returns true if the object is reflected (aka contains the `MLHELPERS_REFLECTED` macro).
template <typename T>
concept reflected = requires { impl::Helper::memberCount<T>::value; };

// Returns the number of reflected members in `T`.
template <reflected T>
inline constexpr std::size_t memberCount = impl::Helper::memberCount<T>::value;

// Returns the name of the `i`-th member.
template <reflected T>
[[nodiscard]] constexpr std::string_view memberName( std::size_t i )
{
    auto array = impl::Helper::memberNamesArray<T>();
    if ( i >= array.size() )
        fatalError( "Internal error: index out of range." );
    return array[i];
}

// Returns the name of the `i`-th member, as a `ConstexprString`.
template <reflected T, std::size_t I>
    requires( I < impl::Helper::memberNamesArray<T>().size() )
constexpr auto constMemberName = []
{
    constexpr auto view = impl::Helper::memberNamesArray<T>()[I];
    ConstexprString<view.size() + 1> ret{};
    std::copy_n( view.data(), view.size(), ret.str );
    return ret;
}();

// Returns the name of the `i`-th member as a C-string.
template <reflected T>
[[nodiscard]] constexpr const char* memberNameCstr( std::size_t i )
{
    auto array = impl::Helper::memberNamesArray<T>();
    if ( i >= array.size() )
        fatalError( "Internal error: index out of range." );
    return array[i].data();
}

// Returns a member pointer to the `I`-th member.
// Works nicely in combination with `constexprFor()`.
template <reflected T, std::size_t I>
[[nodiscard]] constexpr auto memberPointer()
{
    constexpr auto ret = std::get<I>( impl::Helper::memberPointersTuple<T>() );
    static_assert( ret != nullptr ); // Shouldn't happen.
    static_assert(
        std::is_same_v<typename impl::MemPtrOwner<std::remove_const_t<decltype( ret )>>::type, T>,
        "Member pointer specified in `MLHELPERS_REFLECTED` belongs to a wrong class." );
    return ret;
}

// Returns the type of the `I`-th member.
template <reflected T, std::size_t I>
using memberType = RemoveMemPtr<decltype( memberPointer<T, I>() )>;

// Returns the `I`-th member from the `object`.
// Works nicely in combination with `constexprFor()`.
template <std::size_t I, typename T>
    requires reflected<std::remove_cvref_t<T>>
[[nodiscard]] constexpr auto&& member( T&& object )
{
    return std::forward<T>( object ).*Reflection::memberPointer<std::remove_cvref_t<T>, I>();
}

// Returns a `TypeList<...>` of all reflected bases of T, including T itself.
// Shouldn't contain duplicates. We don't support duplicated bases.
// WARNING: The order is unpredictable. MSVC likes to use the inverse base order, while Clang likes the direct order.
template <reflected T>
using BasesAndSelf = impl::Helper::BasesAndSelf<T>;

// `void forEachBaseAndSelf( [const] T& object, F&& func )`.
// Calls `void func( ref )` for each base of `object`, including `object` itself.
// WARNING: The order is unpredictable. MSVC likes to use the inverse base order, while Clang likes the direct order.
MLHELPERS_MAYBE_CONST(
    // clang-format off
    template <reflected T, typename F>
constexpr void forEachBaseAndSelf MLHELPERS_NEST_CVREF( MLHELPERS_CVREF T& object, F&& func )
{
    [&] <typename ...P>( TypeList<P...> )
    {
        MLHELPERS_NEST_CVREF( void MLHELPERS_NEST_CVREF( func MLHELPERS_NEST_CVREF( *static_cast< MLHELPERS_CVREF P* >( &object ) ) ), ... );
    }( BasesAndSelf<T>{} );
} // clang-format on
)

// Returns true if more than one base of `T` (including `T` itself) uses this member name.
template <reflected T>
[[nodiscard]] constexpr bool isMemberNameAmbiguous( std::string_view name )
{
    constexpr auto list = [&]<typename... P>( TypeList<P...> )
    {
        constexpr std::size_t size = ( memberCount<P> + ... + 0 );
        std::array<std::string_view, size> elems;
        std::size_t pos = 0;

        (
            [&]<typename U>
            {
                for ( std::size_t i = 0; i < memberCount<P>; i++ )
                    elems[pos++] = memberName<P>( i );
            }.template operator()<P>(),
            ... );

        std::sort( elems.begin(), elems.end() );
        return elems;
    }( BasesAndSelf<T>{} );
    // Return true if `list` has at least two matching names in it.
    auto it = std::lower_bound( list.begin(), list.end(), name );
    return it != list.end() && it + 1 != list.end() && *( it + 1 ) == name;
}

// Returns `constMemberName<Base, I>`, if it's unambiguous in `Derived` (see `isMemberNameAmbiguous`).
// Otherwise prepends `typeName<Base>() + "::"` to it.
// The return type is a `ConstexprString`.
template <reflected Base, reflected Derived, std::size_t I>
    requires std::is_base_of_v<Base, Derived>
constexpr auto disambiguatedConstMemberName = []
{
    // This could theoretically be constexpr.
    if constexpr ( isMemberNameAmbiguous<Derived>( constMemberName<Base, I>.view() ) )
        return typeNameConstString<Base> + "::" + constMemberName<Base, I>;
    else
        return constMemberName<Base, I>;
}();

// Presents all bases as a single combined flat structure.
namespace Flat
{
// Returns the number of reflected members in `T`.
template <reflected T>
inline constexpr std::size_t memberCount = []<typename... P>( TypeList<P...> )
{
    return ( Reflection::memberCount<P> + ... + std::size_t{} );
}( BasesAndSelf<T>{} );

namespace impl
{
template <std::size_t I, typename Bases>
struct AnalyzeFlatIndex
{};
template <std::size_t I, typename T, typename... P>
    requires( I < Reflection::memberCount<T> )
struct AnalyzeFlatIndex<I, TypeList<T, P...>>
{
    using base = T;
    static constexpr std::size_t subindex = I;
};
template <std::size_t I, typename T, typename... P>
    requires( I >= Reflection::memberCount<T> )
struct AnalyzeFlatIndex<I, TypeList<T, P...>> : AnalyzeFlatIndex<I - Reflection::memberCount<T>, TypeList<P...>>
{};
} // namespace impl

// For a flat member index `I`, returns the base class type that owns that member.
template <reflected T, std::size_t I>
using flatIndexToBase = typename impl::AnalyzeFlatIndex<I, BasesAndSelf<T>>::base;

// For a flat member index `I`, returns the non-flat member index in the base class that owns this member.
template <reflected T, std::size_t I>
constexpr std::size_t flatIndexToIndexInBase = impl::AnalyzeFlatIndex<I, BasesAndSelf<T>>::subindex;

// Returns the type of the `I`-th member.
template <reflected T, std::size_t I>
using memberType = Reflection::memberType<flatIndexToBase<T, I>, flatIndexToIndexInBase<T, I>>;

// Returns the member name as a `ConstexprString`. The name is disambiguated to avoid conflicts between bases.
template <reflected T, std::size_t I>
constexpr auto constMemberName = disambiguatedConstMemberName<flatIndexToBase<T, I>, T, flatIndexToIndexInBase<T, I>>;

// Returns the `I`-th member.
template <std::size_t I, typename T>
    requires reflected<std::remove_cvref_t<T>>
[[nodiscard]] constexpr auto&& member( T&& object )
{
    using type = std::remove_cvref_t<T>;
    return Reflection::member<flatIndexToIndexInBase<type, I>>(
        static_cast<CopyCvrefQualifiers<T&&, flatIndexToBase<type, I>>>( std::forward<T>( object ) ) );
}

} // namespace Flat

} // namespace MLHelpers::Reflection

// Specialize the composite traits.
// NOTE: We use the flat representation here.
template <MLHelpers::Reflection::reflected T>
struct MLHelpers::LowLevelCompositeTraits<T>
{
    static constexpr std::size_t numElems = Reflection::Flat::memberCount<T>;

    template <std::size_t I>
    static constexpr auto& elem( T& target )
    {
        return Reflection::Flat::member<I>( target );
    }

    using ElemNamesAreKnown = void;

    template <std::size_t I>
    static constexpr auto elemName()
    {
        return Reflection::Flat::constMemberName<T, I>;
    }
};

// Provides the information about class members, which can then be obtained using functions from `namespace
// MLHelpers::Reflection`. Example usage:
//     struct A
//     {
//         int x, y, z;
//         MLHELPERS_REFLECTED( ("x",x)("y",y)("z",z) )
//     };
// clang-format off
#define MLHELPERS_REFLECTED( seq ) \
    friend struct MLHelpers::Reflection::impl::Helper; \
    MLHELPERS_IF_NOT_VS_INTELLISENSE( \
        /* Determine self type. */ \
        struct _reflTag \
        {}; \
        [[maybe_unused]] auto _reflSelfTypeHelper()->decltype( void( \
            MLHelpers::Reflection::impl::Helper::SelfTypeWriter<_reflTag, decltype( this )>{} ) ) \
        {} \
        using _reflSelf = MLHelpers::Reflection::impl::Helper::SelfType<_reflTag>; \
        /* Allow detecting this class as a base. */ \
        template < \
            typename _reflTarget, std::enable_if_t<std::is_base_of_v<_reflSelf, _reflTarget>, std::nullptr_t> = nullptr, \
            std::enable_if_t< \
                ( MLHelpers::StatefulMeta::List::PushBack< \
                      MLHelpers::Reflection::impl::Helper::BasesStatefulTag<_reflTarget>, _reflSelf>{}, \
                  false ), \
                std::nullptr_t> = nullptr> \
        [[maybe_unused]] constexpr friend void _reflBaseHelper( void* ) \
        {} \
    ) \
    MLHELPERS_IF_VS_INTELLISENSE( \
        using _reflSelf = void; \
    ) \
    /* Actual reflection information. */ \
    [[maybe_unused]] static constexpr auto _reflMemberPointers = []<template <typename...> typename _reflTuple> \
    { \
        /* We use a proxy template parameter for `std::tuple` to hopefully get better build times. */ \
        return _reflTuple{ MLHELPERS_IF_NOT_VS_INTELLISENSE( MLHELPERS_END( MLHELPERS_IMPL_REFLECTED_LOOP_MEMPTRS_A seq ) ) }; \
    }; \
    [[maybe_unused]] static constexpr std::array<std::string_view, MLHELPERS_SEQ_SIZE( seq )> \
        _reflMemberNames = { MLHELPERS_END( MLHELPERS_IMPL_REFLECTED_LOOP_MEMNAMES_A seq ) };

// clang-format on

#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMPTRS_A( ... ) \
    MLHELPERS_IMPL_REFLECTED_LOOP_MEMPTRS_BODY( __VA_ARGS__ ) MLHELPERS_IMPL_REFLECTED_LOOP_MEMPTRS_B
#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMPTRS_B( ... ) \
    MLHELPERS_IMPL_REFLECTED_LOOP_MEMPTRS_BODY( __VA_ARGS__ ) MLHELPERS_IMPL_REFLECTED_LOOP_MEMPTRS_A
#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMPTRS_A_END
#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMPTRS_B_END
#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMPTRS_BODY( name, ... ) \
    MLHELPERS_CAT( MLHELPERS_IMPL_REFLECTED_LOOP_MEMPTRS_BODY_, __VA_OPT__( WITH_NAME ) ) \
    ( name __VA_OPT__(, ) __VA_ARGS__ )
#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMPTRS_BODY_( member ) &_reflSelf::member,
#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMPTRS_BODY_WITH_NAME( name, member ) &_reflSelf::member,

#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMNAMES_A( ... ) \
    MLHELPERS_IMPL_REFLECTED_LOOP_MEMNAMES_BODY( __VA_ARGS__ ) MLHELPERS_IMPL_REFLECTED_LOOP_MEMNAMES_B
#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMNAMES_B( ... ) \
    MLHELPERS_IMPL_REFLECTED_LOOP_MEMNAMES_BODY( __VA_ARGS__ ) MLHELPERS_IMPL_REFLECTED_LOOP_MEMNAMES_A
#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMNAMES_A_END
#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMNAMES_B_END
#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMNAMES_BODY( name, ... ) \
    MLHELPERS_CAT( MLHELPERS_IMPL_REFLECTED_LOOP_MEMNAMES_BODY_, __VA_OPT__( WITH_NAME ) ) \
    ( name __VA_OPT__(, ) __VA_ARGS__ )
#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMNAMES_BODY_( member ) std::string_view( MLHELPERS_STR( member ) ),
#define MLHELPERS_IMPL_REFLECTED_LOOP_MEMNAMES_BODY_WITH_NAME( name, member ) std::string_view( name ),
