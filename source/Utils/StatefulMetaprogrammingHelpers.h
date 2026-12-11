#pragma once

#include "MetaprogrammingHelpers.h"

// This file contains stateful template metaprogramming helpers.
// If you don't know what this is, you don't need it.

namespace MLHelpers::StatefulMeta
{
// This is a gold mine for ODR violations, hence an anonymous namespace.
namespace
{
namespace List
{
namespace impl
{
// A dummy ADL target.
[[maybe_unused]] constexpr void adl_StmpListElem()
{}

// An ADL tag for the function that returns list elements.
template <typename N, std::size_t I>
struct ElemViewer
{
#if defined( __GNUC__ ) && !defined( __clang__ )
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-template-friend"
#endif
    friend constexpr auto adl_StmpListElem( ElemViewer );
#if defined( __GNUC__ ) && !defined( __clang__ )
#pragma GCC diagnostic pop
#endif
};

// A friend injector for the function that returns list elements.
template <typename N, std::size_t I, typename E>
struct ElemWriter
{
    friend constexpr auto adl_StmpListElem( ElemViewer<N, I> ) { return Tag<E>{}; }
};

// Returns the list size at the current moment.
// `Unique` is a unique type that prevents caching issues.
// `Unique == void` is reserved for the final state of the list.
template <typename N, typename Unique, std::size_t I = 0, typename = void>
struct Size : std::integral_constant<std::size_t, I>
{};

template <typename N, typename Unique, std::size_t I>
struct Size<N, Unique, I, decltype( adl_StmpListElem( ElemViewer<N, I>{} ), void() )>
  : std::integral_constant<std::size_t, Size<N, Unique, I + 1, void>::value>
{};

template <typename N, std::size_t I, typename Unique>
struct Elem
{
    static constexpr decltype( adl_StmpListElem( ElemViewer<N, I>{} ) ) helper() {}
    using type = typename decltype( helper() )::type;
};

// Returns the list elements.
// `I` must be `0..<list size>-1`.
template <typename N, typename I>
struct ElemList
{};

template <typename N, std::size_t... I>
struct ElemList<N, std::index_sequence<I...>>
{
    static constexpr TypeList<typename decltype( adl_StmpListElem( ElemViewer<N, I>{} ) )::type...> helper() {}
    using type = decltype( helper() );
};
} // namespace impl

// Instantiating this type appends type `E` to the list `N`.
// `Unique` is a unique type that prevents caching issues.
// If your list only has unique elements, `Unique == E` is sufficient.
template <typename N, typename E, typename Unique = E>
    requires( !std::is_void_v<Unique> )
struct PushBack : impl::ElemWriter<N, impl::Size<N, Unique>::value, E>
{};

// Returns the current size of the list `N`.
// `Unique` is a unique type that prevents caching issues, which must not collide with the same argument for `PushBack`.
template <typename N, typename Unique = void>
inline constexpr std::size_t size = impl::Size<N, Unique>::value;

// Returns the `I`th element of the list `N`.
// While it may appear to be SFINAE-friendly, it shouldn't be used in this manner to prevent caching issues.
template <typename N, std::size_t I, typename Unique = void>
using Elem = typename impl::Elem<N, I, Unique>::type;

// Returns the elements of the list `N`.
// After you use this, you're not allowed to modify the list!
template <typename N>
using Elems = typename impl::ElemList<N, std::make_index_sequence<impl::Size<N, void>::value>>::type;
} // namespace List

} // namespace

} // namespace MLHelpers::StatefulMeta
