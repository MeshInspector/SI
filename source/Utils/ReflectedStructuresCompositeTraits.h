#pragma once

#include "ConstexprString.h"
#include "GeneralMacros.h"
#include "MetaprogrammingHelpers.h"

#include "MRMesh/MRMeshFwd.h"

// Those are common traits for reflected structures, tuples, and other similar types.

namespace MLHelpers
{

// You can specialize those, but don't use them directly.
// `T` is always cvref-unqualified here.
template <typename T>
struct LowLevelCompositeTraits
{
    using Unspecialized = void; // Remove this from specializations.

#if 0 // Only specializations should have those.
    // None of those strictly need to be constexpr, but having constexpr is recommended.

    // The number of elements.
    static constexpr std::size_t numElems
        // Get element by index.
        // NOTE: We only handle the `T &` case here. The rest are generated automatically.
        template <std::size_t I> static constexpr auto& elem( T& target )
        // Whether element names are known. (Must not exist if unknown.)
        // NOTE: We can't just test if `elemName` is callable,
        //   since we might want to distinguish between empty types with and without names.
        using ElemNamesAreKnown = void;
    // Get element name by index. (OPTIONAL. Must only exist if `ElemNamesAreKnown` exists.)
    template <std::size_t I> static constexpr ConstexprString elemName()
#endif
};

// Whether the traits are specialized for `T`.
// Ignores cvref-qualifiers.
template <typename T>
concept CompositeType = !requires { typename LowLevelCompositeTraits<std::remove_cvref_t<T>>::Unspecialized; };

// Same as `CompositeType`, but also requires element names to be known.
template <typename T>
concept CompositeTypeWithElemNames =
    CompositeType<T> && requires { typename LowLevelCompositeTraits<std::remove_cvref_t<T>>::ElemNamesAreKnown; };

// The public interface for the traits.
namespace Composite
{

// The number of elements.
template <CompositeType T>
static constexpr std::size_t numElems = LowLevelCompositeTraits<std::remove_cvref_t<T>>::numElems;

// Returns the element type by index.
template <CompositeType T, std::size_t I>
    requires( I < numElems<T> )
using ElemType = std::remove_reference_t<decltype( LowLevelCompositeTraits<std::remove_cvref_t<T>>::template elem<I>(
    std::declval<std::remove_cvref_t<T>&>() ) )>;

// Returns the element by index.
template <std::size_t I, CompositeType T>
    requires( I < numElems<T> )
[[nodiscard]] CopyCvrefQualifiers<T, ElemType<T, I>> elem( T&& target )
{
    // Strip cvref-qualifiers, because `elem` in the traits only operates on cvref-unqualified types for simplicity.
    auto& cvUnqualifiedTarget = const_cast<std::remove_cvref_t<T>&>( target );
    // Get the element.
    auto& cvUnqualifiedResult =
        LowLevelCompositeTraits<std::remove_cvref_t<T>>::template elem<I>( cvUnqualifiedTarget );
    // Add back the cvref-qualifiers.
    return static_cast<CopyCvrefQualifiers<T, ElemType<T, I>>>( cvUnqualifiedResult );
}

namespace impl
{
template <typename T, std::size_t I>
constexpr ConstexprString elemNameStorage = LowLevelCompositeTraits<std::remove_cvref_t<T>>::template elemName<I>();
}

// Returns the element name by index.
template <CompositeTypeWithElemNames T, std::size_t I>
    requires( I < numElems<T> )
[[nodiscard]] static constexpr const auto& elemName()
{
    // Must return by const reference, otherwise the result from `.view()` would dangle.
    // Or rather, it wouldn't compile at all, since we `&&`-qualified it.
    return impl::elemNameStorage<T, I>;
}

} // namespace Composite

} // namespace MLHelpers

// Macros to conveniently specialize the traits for structs.

// Specializes the traits for a simple struct, without member names.
// E.g. for `struct A {int foo, bar;};` do `MLHELPERS_COMPOSITE_TRAITS_UNNAMED((A), (foo)(bar))`
#define MLHELPERS_COMPOSITE_TRAITS_UNNAMED( type_, seq_ ) \
    struct ::MLHelpers::LowLevelCompositeTraits<MLHELPERS_IDENTITY type_> \
    { \
        static constexpr std::size_t numElems = MLHELPERS_SEQ_SIZE( seq_ ); \
        template <std::size_t I> \
        static constexpr auto& elem( std::type_identity_t<MLHELPERS_IDENTITY type_>& target ) \
        { \
            constexpr int counterBase = __COUNTER__ + 1; \
            MLHELPERS_END( MLHELPERS_IMPL_COMPOSITE_TRAITS_UNNAMED_LOOP_A seq_ ) \
            static_assert( alwaysFalse<ValueTag<I>> ); \
        } \
    };

// Specializes the traits for a simple struct, with member names.
// E.g. for `struct A {int foo, bar;};` you can do `MLHELPERS_COMPOSITE_TRAITS_UNNAMED((A), (foo)(bar,"bar_name"))`.
// Note the optional member names. `(foo)` is equivalent to `(foo,"foo")`.
#define MLHELPERS_COMPOSITE_TRAITS_NAMED( type_, seq_ ) \
    struct ::MLHelpers::LowLevelCompositeTraits<MLHELPERS_IDENTITY type_> \
    { \
        static constexpr std::size_t numElems = MLHELPERS_SEQ_SIZE( seq_ ); \
        template <std::size_t I> \
        static constexpr auto& elem( std::type_identity_t<MLHELPERS_IDENTITY type_>& target ) \
        { \
            constexpr int counterBase = __COUNTER__ + 1; \
            MLHELPERS_END( MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_MEMBER_LOOP_A seq_ ) \
            static_assert( alwaysFalse<ValueTag<I>> ); \
        } \
        using ElemNamesAreKnown = void; \
        template <std::size_t I> \
        static constexpr auto elemName() \
        { \
            constexpr int counterBase = __COUNTER__ + 1; \
            MLHELPERS_END( MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_NAME_LOOP_A seq_ ) \
            static_assert( alwaysFalse<ValueTag<I>> ); \
        } \
    };

#define MLHELPERS_IMPL_COMPOSITE_TRAITS_UNNAMED_LOOP_A( member_ ) \
    MLHELPERS_IMPL_COMPOSITE_TRAITS_UNNAMED_LOOP_BODY( member_ ) MLHELPERS_IMPL_COMPOSITE_TRAITS_UNNAMED_LOOP_B
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_UNNAMED_LOOP_B( member_ ) \
    MLHELPERS_IMPL_COMPOSITE_TRAITS_UNNAMED_LOOP_BODY( member_ ) MLHELPERS_IMPL_COMPOSITE_TRAITS_UNNAMED_LOOP_A
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_UNNAMED_LOOP_A_END
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_UNNAMED_LOOP_B_END
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_UNNAMED_LOOP_BODY( member_ ) \
    if constexpr ( I == __COUNTER__ - counterBase ) \
        return target.member_; \
    else

#define MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_MEMBER_LOOP_A( ... ) \
    MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_MEMBER_LOOP_BODY( __VA_ARGS__ ) \
    MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_MEMBER_LOOP_B
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_MEMBER_LOOP_B( ... ) \
    MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_MEMBER_LOOP_BODY( __VA_ARGS__ ) \
    MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_MEMBER_LOOP_A
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_MEMBER_LOOP_A_END
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_MEMBER_LOOP_B_END
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_MEMBER_LOOP_BODY( member_, ... ) \
    if constexpr ( I == __COUNTER__ - counterBase ) \
        return target.member_; \
    else

#define MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_NAME_LOOP_A( member_, ... ) \
    MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_NAME_LOOP_BODY( member_, __VA_ARGS__ ) \
    MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_NAME_LOOP_B
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_NAME_LOOP_B( member_, ... ) \
    MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_NAME_LOOP_BODY( member_, __VA_ARGS__ ) \
    MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_NAME_LOOP_A
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_NAME_LOOP_A_END
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_NAME_LOOP_B_END
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_NAME_LOOP_BODY( member_, ... ) \
    if constexpr ( I == __COUNTER__ - counterBase ) \
        return MLHELPERS_CAT( MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_NAME_LOOP_STRING, __VA_OPT__( 1 ) )( \
            member_ __VA_OPT__(, ) __VA_ARGS__ ); \
    else
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_NAME_LOOP_STRING( member_ ) \
    ::MLHelpers::ConstexprString( MLHELPERS_STR( member_ ))
#define MLHELPERS_IMPL_COMPOSITE_TRAITS_NAMED_NAME_LOOP_STRING1( member_, ... ) \
    ::MLHelpers::ConstexprString( __VA_ARGS__ )

// --- Common specializations ---

// Note the `std::same_as<T> U` pattern.
// We don't want to include a bunch of headers here, so we use this trick.

// Tuple-like types.
template <MLHelpers::TupleLike T>
struct MLHelpers::LowLevelCompositeTraits<T>
{
    static constexpr std::size_t numElems = std::tuple_size_v<T>;

    template <std::size_t I>
    static constexpr decltype( auto ) elem( T& target )
    {
        using std::get; // Enable ADL.
        return get<I>( target );
    }
};

// `ImVec2`
struct ImVec2;
template <std::same_as<ImVec2> T>
MLHELPERS_COMPOSITE_TRAITS_UNNAMED( ( T ), (x)( y ) )

// `ImVec4`
struct ImVec4;
template <std::same_as<ImVec4> T>
MLHELPERS_COMPOSITE_TRAITS_UNNAMED( ( T ), (x)(y)(z)( w ) )

// `MR::Vector2`
namespace MR
{
    template <typename T>
    struct Vector2;
}
template <typename T>
MLHELPERS_COMPOSITE_TRAITS_UNNAMED( (MR::Vector2<T>), (x)( y ) )

// `MR::Vector3`
namespace MR
{
    template <typename T>
    struct Vector3;
}
template <typename T>
MLHELPERS_COMPOSITE_TRAITS_UNNAMED( (MR::Vector3<T>), (x)(y)( z ) )

// `MR::Vector4`
namespace MR
{
    template <typename T>
    struct Vector4;
}
template <typename T>
MLHELPERS_COMPOSITE_TRAITS_UNNAMED( (MR::Vector4<T>), (x)(y)(z)( w ) )

// `MR::Matrix2`
namespace MR
{
    template <typename T>
    struct Matrix2;
}
template <typename T>
MLHELPERS_COMPOSITE_TRAITS_UNNAMED( (MR::Matrix2<T>), (x)( y ) )

// `MR::Matrix3`
namespace MR
{
    template <typename T>
    struct Matrix3;
}
template <typename T>
MLHELPERS_COMPOSITE_TRAITS_UNNAMED( (MR::Matrix3<T>), (x)(y)( z ) )

// `MR::Matrix4`
namespace MR
{
    template <typename T>
    struct Matrix4;
}
template <typename T>
MLHELPERS_COMPOSITE_TRAITS_UNNAMED( (MR::Matrix4<T>), (x)(y)(z)( w ) )

template <typename T>
MLHELPERS_COMPOSITE_TRAITS_UNNAMED( (MR::AffineXf<T>), (A)( b ) )

// `MR::Box`
namespace MR
{
    template <typename T>
    struct Box;
}
template <typename T>
MLHELPERS_COMPOSITE_TRAITS_NAMED( (MR::Box<T>), (min)( max ) )

// `MR::EdgePointT`, `MR::EdgePoint` is `EdgePointT<float>`
namespace MR
{
    template <typename T>
    struct EdgePointT;
}
template <typename T>
MLHELPERS_COMPOSITE_TRAITS_NAMED( (MR::EdgePointT<T>), ( e, "edge" )( a, "pos" ) )

// `MR::Plane3`
namespace MR
{
    template <typename T>
    struct Plane3;
}
template <typename T>
MLHELPERS_COMPOSITE_TRAITS_UNNAMED( (MR::Plane3<T>), (n)( d ) )

// `MR::TriPoint`
namespace MR
{
    template <typename T>
    struct TriPoint;
}
template <typename T>
MLHELPERS_COMPOSITE_TRAITS_UNNAMED( (MR::TriPoint<T>), (a)( b ) )

// `MR::MeshTriPointT`, `MR::MeshTriPoint` is `MeshTriPointT<float>`
namespace MR
{
    template <typename T>
    struct MeshTriPointT;
}
template <typename T>
MLHELPERS_COMPOSITE_TRAITS_NAMED( (MR::MeshTriPointT<T>), ( e, "edge" )( bary ) )

// `MR::Line`
namespace MR
{
    template <typename T>
    struct Line;
}
template <typename T>
MLHELPERS_COMPOSITE_TRAITS_NAMED( (MR::Line<T>), ( p, "point" )( d, "dir" ) )
