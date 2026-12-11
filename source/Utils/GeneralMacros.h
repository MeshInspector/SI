#pragma once

#include "exports.h"

#include <type_traits>

#define MLHELPERS_STR( ... ) MLHELPERS_STR_( __VA_ARGS__ )
#define MLHELPERS_STR_( ... ) #__VA_ARGS__

#define MLHELPERS_NULL( ... )
#define MLHELPERS_IDENTITY( ... ) __VA_ARGS__
#define MLHELPERS_IDENTITY2( ... ) __VA_ARGS__
#define MLHELPERS_IDENTITY3( ... ) __VA_ARGS__
#define MLHELPERS_IDENTITY4( ... ) __VA_ARGS__
#define MLHELPERS_IDENTITY5( ... ) __VA_ARGS__
#define MLHELPERS_COMMA( ... ) ,
#define MLHELPERS_PAR_OPEN( ... ) (
#define MLHELPERS_PAR_CLOSE( ... ) )
#define MLHELPERS_MUST_BE_EMPTY() // Only callable without arguments.

// Returns the first element of a comma-separated list.
#define MLHELPERS_VA_FIRST( ... ) MLHELPERS_IMPL_VA_FIRST( __VA_ARGS__, )
#define MLHELPERS_IMPL_VA_FIRST( x, ... ) x
// Removes the first element from a comma-separated list.
#define MLHELPERS_VA_NO_FIRST( x, ... ) __VA_ARGS__

#define MLHELPERS_CAT( a, b ) MLHELPERS_CAT_( a, b )
#define MLHELPERS_CAT_( a, b ) a##b

#define MLHELPERS_END( ... ) MLHELPERS_END_( __VA_ARGS__ )
#define MLHELPERS_END_( ... ) __VA_ARGS__##_END

// Given a sequence of the form `(...)(...)(...)`, returns the number of elements.
// For an empty argument returns 0.
// In general, the returned number has the form `(0+1+1+1)`
#define MLHELPERS_SEQ_SIZE( seq ) ( 0 MLHELPERS_END( MLHELPERS_IMPL_SEQ_SIZE_A seq ) )
#define MLHELPERS_IMPL_SEQ_SIZE_A( ... ) +1 MLHELPERS_IMPL_SEQ_SIZE_B
#define MLHELPERS_IMPL_SEQ_SIZE_B( ... ) +1 MLHELPERS_IMPL_SEQ_SIZE_A
#define MLHELPERS_IMPL_SEQ_SIZE_A_END
#define MLHELPERS_IMPL_SEQ_SIZE_B_END

// Given `(a)b`, expands to `a`.
#define MLHELPERS_SEQ_FIRST( ... ) MLHELPERS_IMPL_SEQ_FIRST __VA_ARGS__ )
#define MLHELPERS_IMPL_SEQ_FIRST( ... ) __VA_ARGS__ MLHELPERS_NULL(

// Platform detection.
#ifdef _WIN32
#define MLHELPERS_IF_WINDOWS( ... ) __VA_ARGS__
#define MLHELPERS_IF_NOT_WINDOWS( ... )
#else
#define MLHELPERS_IF_WINDOWS( ... )
#define MLHELPERS_IF_NOT_WINDOWS( ... ) __VA_ARGS__
#endif
#ifdef __EMSCRIPTEN__
#define MLHELPERS_IF_EMSCRIPTEN( ... ) __VA_ARGS__
#define MLHELPERS_IF_NOT_EMSCRIPTEN( ... )
#else
#define MLHELPERS_IF_EMSCRIPTEN( ... )
#define MLHELPERS_IF_NOT_EMSCRIPTEN( ... ) __VA_ARGS__
#endif

// Compiler detection.
#if defined( _MSC_VER ) && !defined( __clang__ )
#define MLHELPERS_IF_MSVC( ... ) __VA_ARGS__
#define MLHELPERS_IF_NOT_MSVC( ... )
#else
#define MLHELPERS_IF_MSVC( ... )
#define MLHELPERS_IF_NOT_MSVC( ... ) __VA_ARGS__
#endif
#ifdef __clang__
#define MLHELPERS_IF_CLANG( ... ) __VA_ARGS__
#define MLHELPERS_IF_NOT_CLANG( ... )
#else
#define MLHELPERS_IF_CLANG( ... )
#define MLHELPERS_IF_NOT_CLANG( ... ) __VA_ARGS__
#endif

// Feature detection.
#ifdef MLHELPERS_DISABLE_VOXELS
#define MLHELPERS_IF_VOXELS_AVAILABLE( ... )
#define MLHELPERS_IF_NOT_VOXELS_AVAILABLE( ... ) __VA_ARGS__
#else
#define MLHELPERS_IF_VOXELS_AVAILABLE( ... ) __VA_ARGS__
#define MLHELPERS_IF_NOT_VOXELS_AVAILABLE( ... )
#endif

// Those macros detect whether we're in Visual Studio's Intelliense or not.
#ifdef __INTELLISENSE__
#define MLHELPERS_IF_VS_INTELLISENSE( ... ) __VA_ARGS__
#define MLHELPERS_IF_NOT_VS_INTELLISENSE( ... )
#else
#define MLHELPERS_IF_VS_INTELLISENSE( ... )
#define MLHELPERS_IF_NOT_VS_INTELLISENSE( ... ) __VA_ARGS__
#endif

// Macros to control compiler diagnostics.
#if defined( _MSC_VER ) && !defined( __clang__ )
// For MSVC.
#define MLHELPERS_DIAGNOSTICS_PUSH _Pragma( "warning(push)" )
#define MLHELPERS_DIAGNOSTICS_POP _Pragma( "warning(pop)" )
#define MLHELPERS_DIAGNOSTICS_IGNORE( name_ ) _Pragma( MLHELPERS_STR( warning(disable:name_) ) )
#define MLHELPERS_DIAGNOSTICS_ID_DEPRECATION 4996
#else
// For GCC and Clang.
#define MLHELPERS_DIAGNOSTICS_PUSH _Pragma( "GCC diagnostic push" )
#define MLHELPERS_DIAGNOSTICS_POP _Pragma( "GCC diagnostic push" )
#define MLHELPERS_DIAGNOSTICS_IGNORE( name_ ) _Pragma( MLHELPERS_STR( GCC diagnostic ignored name_ ) )
#define MLHELPERS_DIAGNOSTICS_ID_DEPRECATION "-Wdeprecated-declarations"
#endif

#define MLHELPERS_IGNORE_DEPRECATION( ... ) \
    MLHELPERS_DIAGNOSTICS_PUSH \
    MLHELPERS_DIAGNOSTICS_IGNORE( MLHELPERS_DIAGNOSTICS_ID_DEPRECATION ) \
    __VA_ARGS__ \
    MLHELPERS_DIAGNOSTICS_POP

namespace MLHelpers::ScopeGuardsDetails
{
template <typename T, bool CanThrow>
class Object
{
    T lambda;
public:
    Object( std::integral_constant<bool, CanThrow>, T&& lambda ) : lambda( std::move( lambda ) ) {}

    Object( const Object& ) = delete;
    Object& operator=( const Object& ) = delete;

    ~Object() noexcept( !CanThrow ) { lambda(); }
};

} // namespace MLHelpers::ScopeGuardsDetails

// A basic scope guard implementation. `...` is one or more statements.
// Example usage:
//     FILE* file = std::fopen("foo.txt", "r");
//     if ( !file ) throw whatever;
//     MLHELPERS_FINALLY( std::fclose( file ); ); // This will be called when leaving the scope, normally or because of
//     an exception.
//     // Do something with `file` here, it will always be closed automatically.
#define MLHELPERS_FINALLY( ... ) \
    ::MLHelpers::ScopeGuardsDetails::Object MLHELPERS_IMPL_FINALLY_CAT( _scopeGuardObject_, __COUNTER__ ) \
    { \
        std::false_type{}, \
            [&]() -> void \
        { \
            __VA_ARGS__ \
        } \
    }

// Internal, don't touch.
#define MLHELPERS_IMPL_FINALLY_CAT( x, y ) MLHELPERS_IMPL_FINALLY_CAT_( x, y )
#define MLHELPERS_IMPL_FINALLY_CAT_( x, y ) x##y

// Same as `MLHELPERS_FINALLY(...)`, but only executes the code if we're leaving the scope because of an exception.
#define MLHELPERS_FINALLY_ON_THROW( ... ) \
    ::MLHelpers::ScopeGuardsDetails::Object MLHELPERS_IMPL_FINALLY_CAT( _scopeGuardObject_, __COUNTER__ ) \
    { \
        std::false_type{}, \
            [&, _scopeGuardExcCount_ = ::std::uncaught_exceptions()]() -> void \
        { \
            if ( _scopeGuardExcCount_ < ::std::uncaught_exceptions() ) \
            { \
                __VA_ARGS__ \
            } \
        } \
    }

// Same as `MLHELPERS_FINALLY(...)`, but only executes the code if we're leaving the scope normally (NOT because of an
// exception).
#define MLHELPERS_FINALLY_ON_SUCCESS( ... ) \
    ::MLHelpers::ScopeGuardsDetails::Object MLHELPERS_IMPL_FINALLY_CAT( _scopeGuardObject_, __COUNTER__ ) \
    { \
        std::true_type{}, \
            [&, _scopeGuardExcCount_ = ::std::uncaught_exceptions()]() -> void \
        { \
            if ( _scopeGuardExcCount_ >= ::std::uncaught_exceptions() ) \
            { \
                __VA_ARGS__ \
            } \
        } \
    }

// This macro returns the copy of the parameter with some fields modified.
// Example:
//     ImVec4 a = ...;
//     ImVec4 b = MLHELPERS_ADJUST( a, _.w *= 0.8 );
#define MLHELPERS_ADJUST( object, ... ) \
    [&] \
    { \
        auto _ = object; \
        __VA_ARGS__; \
        return _; \
    }()

// Duplicates the code passed to the parameter, with and without `const`.
// Example:
//     MLHELPERS_MAYBE_CONST( MLHELPERS_CVREF int& getFoo() MLHELPERS_CVREF {...} )
// This expands to:
//           int& getFoo()       {...}
//     const int& getFoo() const {...}
// As you can see, the parameter is duplicated. In the first duplication, `MLHELPERS_CVREF` is replaced with nothing,
// and in the second one it's replaced with `const`. You can have more than one function per macro.
//
// There's a technical limitation: you can't normally have `MLHELPERS_CVREF` inside of parentheses `(...)`.
// If you want to do that, you must precede those parentheses with `MLHELPERS_NEST_CVREF`.
// This syntax is ugly and should be avoided. Consider writing two separate functions in this case.
// For example, this is wrong and will not compile:
//     MLHELPERS_MAYBE_CONST( MLHELPERS_CVREF int& getFoo( MLHELPERS_CVREF int& ) )
// You must do this instead:
//     MLHELPERS_MAYBE_CONST( MLHELPERS_CVREF int& getFoo MLHELPERS_NEST_CVREF( MLHELPERS_CVREF int& ) )
// This expands to:
//           int& getFoo(       int& )
//     const int& getFoo( const int& )
#define MLHELPERS_MAYBE_CONST( ... ) \
    MLHELPERS_IMPL_CVREF_NONE_A( MLHELPERS_NULL, __VA_ARGS__ ) \
    () MLHELPERS_IMPL_CVREF_CONST_A( MLHELPERS_NULL, __VA_ARGS__ )()

#define MLHELPERS_CVREF )(MLHELPERS_IDENTITY,
#define MLHELPERS_NEST_CVREF( ... ) )(MLHELPERS_PAR_OPEN,)(MLHELPERS_NULL, __VA_ARGS__)(MLHELPERS_PAR_CLOSE,)(MLHELPERS_NULL,

#define MLHELPERS_IMPL_CVREF_BODY( cv, macro, ... ) macro( cv ) __VA_ARGS__

#define MLHELPERS_IMPL_CVREF_NONE_A( ... ) \
    __VA_OPT__( MLHELPERS_IMPL_CVREF_BODY(, __VA_ARGS__ ) MLHELPERS_IMPL_CVREF_NONE_B )
#define MLHELPERS_IMPL_CVREF_NONE_B( ... ) \
    __VA_OPT__( MLHELPERS_IMPL_CVREF_BODY(, __VA_ARGS__ ) MLHELPERS_IMPL_CVREF_NONE_A )
#define MLHELPERS_IMPL_CVREF_CONST_A( ... ) \
    __VA_OPT__( MLHELPERS_IMPL_CVREF_BODY( const, __VA_ARGS__ ) MLHELPERS_IMPL_CVREF_CONST_B )
#define MLHELPERS_IMPL_CVREF_CONST_B( ... ) \
    __VA_OPT__( MLHELPERS_IMPL_CVREF_BODY( const, __VA_ARGS__ ) MLHELPERS_IMPL_CVREF_CONST_A )

// Creates a "self" typedef in a class.
// When used at class scope, `MLHELPERS_DEFINE_SELF_TYPEDEF( T )` expands to `using T = <this class>;`.

namespace MLHelpers::impl::Macros::SelfType
{
template <typename T>
struct Reader
{
    friend constexpr auto adl_getMacroSelfType( Reader<T> );
};

template <typename T, typename U>
struct Writer
{
    friend constexpr auto adl_getMacroSelfType( Reader<T> ) { return U{}; }
};

// Dummy ADL target.
constexpr void adl_getMacroSelfType()
{}

template <typename T>
using Read = std::remove_pointer_t<decltype( adl_getMacroSelfType( Reader<T>{} ) )>;
} // namespace MLHelpers::impl::Macros::SelfType

#define MLHELPERS_DEFINE_SELF_TYPEDEF( name_ ) \
    struct MLHELPERS_CAT( _macroSelfTag, name_ ) \
    {}; \
    auto MLHELPERS_CAT( _macroSelfHelper, name_ )()->decltype( void( \
        MLHelpers::impl::Macros::SelfType::Writer<MLHELPERS_CAT( _macroSelfTag, name_ ), decltype( this )>{} ) ) \
    {} \
    using name_ = MLHelpers::impl::Macros::SelfType::Read<MLHELPERS_CAT( _macroSelfTag, name_ )>;

// Conditional attributes.
#if __has_cpp_attribute( no_unique_address )
#define MLHELPERS_NO_UNIQUE_ADDRESS [[no_unique_address]]
#else
#define MLHELPERS_NO_UNIQUE_ADDRESS
#endif

// Generates operators `&`, `|`, `~` for the enum type specified as a parameter.
// Must be used at namespace scope, right after the enum.
#define MLHELPERS_MAKE_FLAG_OPERATORS( type_ ) MLHELPERS_MAKE_FLAG_OPERATORS_P(, type_ )
// Like `MLHELPERS_MAKE_FLAG_OPERATORS`, but for use at class scope.
#define MLHELPERS_MAKE_FLAG_OPERATORS_AT_CLASS_SCOPE( type_ ) MLHELPERS_MAKE_FLAG_OPERATORS_P( friend, type_ )
#define MLHELPERS_MAKE_FLAG_OPERATORS_P( prefix_, type_ ) \
    [[nodiscard]] prefix_ constexpr type_ operator~( type_ a ) \
    { \
        return (type_)( ~std::underlying_type_t<type_>( a ) ); \
    } \
    [[nodiscard]] prefix_ constexpr type_ operator&( type_ a, type_ b ) \
    { \
        return (type_)( std::underlying_type_t<type_>( a ) & std::underlying_type_t<type_>( b ) ); \
    } \
    [[nodiscard]] prefix_ constexpr type_ operator|( type_ a, type_ b ) \
    { \
        return (type_)( std::underlying_type_t<type_>( a ) | std::underlying_type_t<type_>( b ) ); \
    } \
    prefix_ constexpr type_& operator&=( type_& a, type_ b ) \
    { \
        return a = a & b; \
    } \
    prefix_ constexpr type_& operator|=( type_& a, type_ b ) \
    { \
        return a = a | b; \
    } \
    [[nodiscard]] prefix_ constexpr type_ operator*( type_ a, bool b ) \
    { \
        return b ? a : type_{}; \
    } \
    [[nodiscard]] prefix_ constexpr type_ operator*( bool a, type_ b ) \
    { \
        return a ? b : type_{}; \
    } \
    prefix_ constexpr type_& operator*=( type_& a, bool b ) \
    { \
        return a = a * b; \
    }
