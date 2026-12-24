#pragma once

#include "Compression.h"
#include "EncryptionBase64.h"
#include "GeneralMacros.h"
#include "Logs.h"
#include "MetaprogrammingHelpers.h"
#include "PathUtils.h"
#include "ReflectedStructuresCompositeTraits.h"
#include "Reflection.h"
#include "StringHelpers.h"
#include "TypeNamesConstexprString.h"

#include "MRMesh/MRMeshFwd.h"
#include "MRPch/MRFmt.h"

#include <json/json.h>
#include <magic_enum/magic_enum.hpp>

// Converts various types to and from JSON.
// Provides two public functions: `JsonReflection::deserializeObject` and `JsonReflection::serializeObject`.

/* WHAT IS SUPPORTED
 * We support following types:
 * - strings
 * - numbers, including booleans
 * - standard containers
 * - tuples, including tuple-like types like pairs
 * - `std::optional`s, `std::variant`s
 * - classes, but they need to have the `MLHELPERS_REFLECTED` macro in them
 * - some MR types
 * - ...
 */

// HOW TO ADD SUPPORT FOR YOUR OWN TYPES
/* - Option A: For simple classes under your control.
 * Use the `MLHELPERS_REFLECTED` macro. Example:
 *     struct A
 *     {
 *         int x;
 *         float y;
 *         MLHELPERS_REFLECTED( (x)(y) )
 *     };
 *     std::cout << getConfig<A, "foo">().x << '\n';
 *
 * In case you want JSON field name to be different from the class field name, then you may specify it in the macro like
 * so: MLHELPERS_REFLECTED( ("x_name_in_json",x)("y_name_in_json",y) )
 */
/* - Option B: For any types.
 * Let's say T is the type you want to serialize.
 * Choose a serializable type U that you can easily convert to and from T.
 * Provide the functions to convert between those types. `U` must be default-constructible.
 *
 * Where to add them:
 * * If the type T is under your control, they should be in the same file.
 * * If the type T is not under your control, you can try adding them in this file,
 *   but ONLY if it doesn't require any additional includes. If you can't, create a separate file.
 *
 * If T is a class under your control, you can (but don't have to) define
 *   the functions as `friend`s inside of the class.
 * Otherwise the functions have to be defined EITHER in the SAME NAMESPACE as T, OR in `namespace
 * MLHelpers::JsonConversion`.
 *
 * The functions must look like this:
 *     // Can also return by (normally const) reference.
 *     U adl_toSerializableFormat( std::nullptr_t, const T& object );
 *     // Can take `proxy` by value, if it's a small type.
 *     void adl_fromSerializableFormat( std::nullptr_t, T& object, const U& proxy );
 * They can throw to report failures. The first parameter is unused.
 *
 * NOTE: The object is not cleared in any way before being passed to `adl_fromSerializableFormat`.
 * Don't assume that you'll get a default-constructed object.
 *
 * Example 1: Functions inside of a class.
 *     struct A
 *     {
 *         friend U adl_toSerializableFormat( std::nullptr_t, const A& object ) { ... }
 *         friend void adl_fromSerializableFormat( std::nullptr_t, A& object, const U& proxy ) { ... }
 *     };
 * Example 2: Functions in the same namespace as the type (not necessarily a class).
 *     struct A {};
 *     U adl_toSerializableFormat( std::nullptr_t, const A& object ) { ... }
 *     void adl_fromSerializableFormat( std::nullptr_t, A& object, const U& proxy ) { ... }
 * Example 3: Functions in `namespace MLHelpers::JsonConversion`.
 *     namespace MLHelpers
 *     {
 *         namespace Foo { struct A {}; }
 *         namespace JsonConversion
 *         {
 *             U adl_toSerializableFormat( std::nullptr_t, const A& object ) { ... }
 *             void adl_fromSerializableFormat( std::nullptr_t, A& object, const U& proxy ) { ... }
 *         }
 *     }
 *
 * You can also use `JsonReflection::FlagsParam<F>` instead of `std::nullptr_t` to check the flags,
 * where `F` is a template parameter of type `JsonReflection::Flags`.
 */

namespace MLHelpers::JsonReflection
{
enum class Flags
{
    none = 0,
    // Allow classes like `std::string_view` (they'll point into the JSON). Be careful, or you'll get dangling views.
    allowDeserializingViews = 1 << 0,
    // Silently skip unused members in the JSON.
    allowUnusedItems = 1 << 1,
    // Silently skip missing members in the JSON, retaining the current values in the deserialization target.
    allowMissingItems = 1 << 2,
    // Allow raw `Json::Value` to be serialized/deserialized. This is normally disallowed for type safety.
    allowRawJson = 1 << 3,
};
MLHELPERS_MAKE_FLAG_OPERATORS( Flags )
using enum Flags;

namespace impl
{
template <typename T>
std::basic_string<T> join_strings( std::vector<std::basic_string<T>> vValues, std::basic_string<T> strDelim )
{
    std::basic_string<T> strRet;
    typename std::vector<std::basic_string<T>>::iterator it( vValues.begin() );
    if ( it != vValues.end() ) // The vector is not empty
    {
        strRet = *it;
        while ( ++it != vValues.end() )
            strRet += strDelim + *it;
    }
    return strRet;
}

// This the customization point. Use `deserializeObject()` to invoke it.
// It shouldn't check for `json` being null.
template <typename T, Flags F>
struct TypeConverter
{
    // Should return false if the parsing fails. You can instead throw to provide a custom error message.
    static bool fromJson( T& target, const Json::Value& json ) = delete;
    // Is not expected to fail, but can throw.
    static void toJson( const T& target, Json::Value& json ) = delete;

    // Don't copy this when specializing.
    using NotSpecialized = void;
};

template <typename T, Flags F>
concept TypeIsOptionalWhenDeserializing = requires { typename TypeConverter<T, F>::AllowNullJson; };

// If `Enable == true`, has `using AllowNullJson`. Use this as a base for `TypeConverter`.
template <bool Enable>
struct MaybeOptionalWhenDeserializing
{};
template <>
struct MaybeOptionalWhenDeserializing<true>
{
    using AllowNullJson = void;
};

// Modifies a type in preparation for it being deserialized. The point is to remove constness recursively.
template <typename T>
struct PrepareTypeForDeserialization
{
    using type = std::remove_cvref_t<T>;
};
template <typename A, typename B>
struct PrepareTypeForDeserialization<std::pair<A, B>>
{
    using type =
        std::pair<typename PrepareTypeForDeserialization<A>::type, typename PrepareTypeForDeserialization<B>::type>;
};
template <typename... P>
struct PrepareTypeForDeserialization<std::tuple<P...>>
{
    using type = std::tuple<typename PrepareTypeForDeserialization<P>::type...>;
};
} // namespace impl

template <typename T, Flags F>
concept Serializable = !requires { typename impl::TypeConverter<T, F>::NotSpecialized; };

// Deserializes the object from JSON.
// Do not specialize this! Read the comment at the beginning of this file, or at least specialize `impl::TypeConverter`.
template <Flags F = Flags::none, typename T>
    requires( !std::is_const_v<T> )
void deserializeObject( T& target, const Json::Value& json )
{
    // Static assertion to prevent instantiation with RestrictedClass
    static_assert(
        !std::is_same<T, MR::MeshTriPoint>::value,
        "MR::MeshTriPoint is not allowed for serialization! It is EdgeId based. But EdgeId's are not maintained during loading/saving" );
    static_assert( Serializable<T, F>, "Don't know how to serialize/deserialize this type." );
    if ( json.isNull() && !impl::TypeIsOptionalWhenDeserializing<T, F> )
    {
        Logs::error( "The JSON element is missing." );
        throw std::runtime_error( "The JSON element is missing." );
    }
    if ( !impl::TypeConverter<T, F>::fromJson( target, json ) )
    {
        Logs::error( "Incorrect field type, expected `{}`.", typeName<T>() );
        throw std::runtime_error( MLHELPERS_FMT( "Incorrect field type, expected `{}`.", typeName<T>() ) );
    }
}

// Deserializes the object from JSON.
// A potentially less optimal overload that returns the object by value, rather than writing it to a reference.
// This overload doesn't work with `allowMissingItems`, because there's no original object to retain members from.
// Do not specialize this! Read the comment at the beginning of this file, or at least specialize `impl::TypeConverter`.
template <typename T, Flags F = Flags::none>
    requires( !std::is_const_v<T> )
[[nodiscard]] T deserializeObject( const Json::Value& json )
{
    // Static assertion to prevent instantiation with RestrictedClass
    static_assert(
        !std::is_same<T, MR::MeshTriPoint>::value,
        "MR::MeshTriPoint is not allowed for serialization! It is EdgeId based. But EdgeId's are not maintained during loading/saving" );

    static_assert( Serializable<T, F>, "Don't know how to serialize/deserialize this type." );
    T ret{};
    (deserializeObject<F>)( ret, json ); // Parentheses prevent unwanted ADL.
    return ret;
}

// The first member of `T` that `deserializeObject<F>` would find missing in the object @p json, none when all are there.
template <Flags F = Flags::none, CompositeTypeWithElemNames T>
[[nodiscard]] std::optional<std::string> findMissingRequiredMember( const Json::Value& json )
{
    std::optional<std::string> missingMember;
    if constexpr ( !bool( F & allowMissingItems ) )
    {
        constexprFor<Composite::numElems<T>>(
            [&]( auto index )
            {
                constexpr auto i = index.value;
                if constexpr ( !impl::TypeIsOptionalWhenDeserializing<Composite::ElemType<T, i>, F> )
                {
                    const auto memberName = Composite::elemName<T, i>().view();
                    if ( json[memberName.data()].isNull() )
                        missingMember = std::string( memberName );
                }
                return missingMember.has_value();
            } );
    }
    return missingMember;
}

// Serializes the object to JSON.
// Do not specialize this! Read the comment at the beginning of this file, or at least specialize `impl::TypeConverter`.
template <Flags F = Flags::none, typename T>
[[nodiscard]] Json::Value serializeObject( const T& target )
{
    // Static assertion to prevent instantiation with RestrictedClass
    static_assert(
        !std::is_same<T, MR::MeshTriPoint>::value,
        "MR::MeshTriPoint is not allowed for serialization! It is EdgeId based. But EdgeId's are not maintained during loading/saving" );
    static_assert( Serializable<T, F>, "Don't know how to serialize/deserialize this type." );
    Json::Value ret;
    impl::TypeConverter<T, F>::toJson( target, ret );
    return ret;
}

// Can serve as a parameter of `adl_{to,from}SerializableFormat()` in place of `std::nullptr_t`.
// It also allows us to find those functions in this namespace too,
// in addition to the normal ADL namespaces.
template <Flags F>
struct FlagsParam
{
    static constexpr Flags flags = F;
    operator std::nullptr_t() noexcept { return nullptr; }
};

// A variant of two types. `Many` must serialize to `{...}` or `[...]`, and `One` to something else.
template <typename One, typename Many>
struct OneOrMany
{
    std::variant<One, Many> var;
};

template <typename One, typename Many, Flags F>
struct impl::TypeConverter<OneOrMany<One, Many>, F>
{
    static bool jsonIsMany( const Json::Value& json ) { return json.isObject() || json.isArray(); }

    static bool fromJson( OneOrMany<One, Many>& target, const Json::Value& json )
    {
        if ( jsonIsMany( json ) )
            (deserializeObject<F>)( target.var.template emplace<Many>(), json );
        else
            (deserializeObject<F>)( target.var.template emplace<One>(), json );
        return true;
    }

    static void toJson( const OneOrMany<One, Many>& target, Json::Value& json )
    {
        std::visit( [&]( auto& elem ) { json = (serializeObject<F>)( elem ); }, target.var );
        if ( jsonIsMany( json ) != ( target.var.index() == 1 ) )
            throw std::runtime_error( "Bad `OneOrMany` serializer." );
    }
};

} // namespace MLHelpers::JsonReflection

// Template specializations that perform the conversion for specific types.
namespace MLHelpers::JsonReflection::impl
{
template <Flags F>
struct TypeConverter<Json::Value, F>
{
    static_assert( bool( F & Flags::allowRawJson ), "Raw JSON serialization is disabled." );

    using AllowNullJson = void;

    static bool fromJson( Json::Value& target, const Json::Value& json )
    {
        target = json;
        return true;
    }

    static void toJson( const Json::Value& target, Json::Value& json ) { json = target; }
};

template <Flags F>
struct TypeConverter<std::nullptr_t, F>
{
    using AllowNullJson = void;

    static bool fromJson( std::nullptr_t&, const Json::Value& json )
    {
        if ( !json.isNull() )
            throw std::runtime_error( "Expected `null`." );
        return true;
    }

    static void toJson( const std::nullptr_t&, Json::Value& json ) { json = Json::ValueType::nullValue; }
};

template <std::integral T, Flags F>
struct TypeConverter<T, F>
{
    static bool fromJson( T& target, const Json::Value& json )
    {
        if ( std::is_signed_v<T> ? !json.isInt64() : !json.isUInt64() )
            return false;
        std::conditional_t<std::is_signed_v<T>, std::int64_t, std::uint64_t> value;
        if constexpr ( std::is_signed_v<T> )
            value = json.asInt64();
        else
            value = json.asUInt64();
        target = T( value );
        // Replace `char` with `[un]signed char`, and leave any other type unchanged.
        // We need this because `std::cmp_not_equal` doesn't like `char`s.
        using AdjustedType = std::conditional_t<
            std::is_same_v<T, char>, std::conditional_t<std::is_signed_v<char>, signed char, unsigned char>, T>;
        if ( std::cmp_not_equal( AdjustedType( target ), value ) )
            throw std::runtime_error( "The value is out of range." );
        return true;
    }

    static void toJson( const T& target, Json::Value& json )
    {
        static_assert( sizeof( T ) <= 8, "JsonCpp doesn't support integral types larger than 64 bits." );
        json = std::conditional_t<std::is_signed_v<T>, Json::Int64, Json::UInt64>( target );
    }
};

template <std::floating_point T, Flags F>
struct TypeConverter<T, F>
{
    static constexpr std::string_view strPosInf = "+inf", strNegInf = "-inf", strNan = "nan";

    static bool fromJson( T& target, const Json::Value& json )
    {
        static_assert(
            sizeof( T ) <= sizeof( double ),
            "JsonCpp doesn't provide floating-point values with precision higher than `double`." );
        if ( json.isString() )
        {
            auto str = json.asString();
            if ( str == strPosInf )
            {
                target = std::numeric_limits<T>::infinity();
                return true;
            }
            else if ( str == strNegInf )
            {
                target = -std::numeric_limits<T>::infinity();
                return true;
            }
            else if ( str == strNan )
            {
                target = std::numeric_limits<T>::quiet_NaN();
                return true;
            }
        }
        if ( json.isDouble() )
        {
            target = T( json.asDouble() );
            return true;
        }

        throw std::runtime_error(
            "Expected a fractional number or a string representing a special value, one of: `" +
            std::string( strPosInf ) + "`, `" + std::string( strNegInf ) + "`, `" + std::string( strNan ) + "`." );
    }

    static void toJson( const T& target, Json::Value& json )
    {
        if ( std::isfinite( target ) )
            json = target;
        else if ( std::isnan( target ) )
            json = std::string( strNan );
        else if ( target > 0 )
            json = std::string( strPosInf );
        else
            json = std::string( strNegInf );
    }
};

template <Flags F>
struct TypeConverter<bool, F>
{
    static bool fromJson( bool& target, const Json::Value& json )
    {
        if ( !json.isBool() )
            return false;
        target = json.asBool();
        return true;
    }

    static void toJson( const bool& target, Json::Value& json ) { json = target; }
};

template <Flags F>
struct TypeConverter<std::string, F>
{
    using alwaysSerializesToString = void;

    static bool fromJson( std::string& target, const Json::Value& json )
    {
        if ( !json.isString() )
            throw std::runtime_error( "Expected a string." );
        target = json.asString();
        return true;
    }

    static void toJson( const std::string& target, Json::Value& json ) { json = target; }
};

template <Flags F>
struct TypeConverter<std::string_view, F>
{
    using alwaysSerializesToString = void;

    static bool fromJson( std::string_view& target, const Json::Value& json )
    {
        static_assert(
            bool( F & Flags::allowDeserializingViews ),
            "Deserializing string views is not allowed, since they might become dangling." );
        if ( !json.isString() )
            throw std::runtime_error( "Expected a string." );
        target = json.asCString();
        return true;
    }

    static void toJson( const std::string_view& target, Json::Value& json ) { json = std::string( target ); }
};

template <typename T>
concept HasMinimalBitwiseOps = requires( T t ) {
    t & t;
    t | t;
};

constexpr void adl_defaultDeserializedEnumValue()
{} // A dummy ADL target.

// If the enum matches, it can be deserialized from `null`, returning this value.
template <typename T>
concept HasDefaultEnumValue = requires( T t ) {
    { adl_defaultDeserializedEnumValue( t ) } -> std::same_as<T>;
};

template <typename T>
struct EnumTypeConverterBase
{};
template <HasDefaultEnumValue T>
struct EnumTypeConverterBase<T>
{
    using AllowNullJson = void;
};

template <typename T, Flags F>
    requires std::is_enum_v<T>
struct TypeConverter<T, F> : EnumTypeConverterBase<T>
{
    using alwaysSerializesToString = void;

    using Underlying = std::make_unsigned_t<std::underlying_type_t<T>>;

    static bool fromJson( T& target, const Json::Value& json )
    {
        // From null.
        if constexpr ( HasDefaultEnumValue<T> )
        {
            if ( json.isNull() )
            {
                target = adl_defaultDeserializedEnumValue( T{} );
                return true;
            }
        }

        // If this enum has bitwise operators overloaded, try parsing it as an array of flags.
        if ( json.isArray() && HasMinimalBitwiseOps<T> )
        {
            target = T{};

            for ( const Json::Value& elemJson : json )
            {
                if ( !elemJson.isString() )
                    throw std::runtime_error( "Expected array elements to be strings." );

                auto elem = magic_enum::enum_cast<T>( elemJson.asString() );
                if ( !elem )
                    throw std::runtime_error( MLHELPERS_FMT(
                        "Unknown flag `{}` for type `{}`.\nExpected one of: {}", elemJson.asString(), typeName<T>(),
                        join_strings<char>(
                            { magic_enum::enum_names<T>().begin(), magic_enum::enum_names<T>().end() }, ", " ) ) );

                target = T( Underlying( target ) | Underlying( *elem ) );
            }

            return true;
        }

        if ( !json.isString() )
            throw std::runtime_error( MLHELPERS_FMT(
                "Expected a string, representing a named constant of type `{}`.\nOne of: {}{}", typeName<T>(),
                join_strings<char>( { magic_enum::enum_names<T>().begin(), magic_enum::enum_names<T>().end() }, ", " ),
                HasMinimalBitwiseOps<T> ? "\nCan also accept an array of flags." : "" ) );

        auto opt = magic_enum::enum_cast<T>( json.asString() );
        if ( !opt )
            throw std::runtime_error( MLHELPERS_FMT(
                "Unknown named constant `{}` for type `{}`.\nExpected one of: {}", json.asString(), typeName<T>(),
                join_strings<char>(
                    { magic_enum::enum_names<T>().begin(), magic_enum::enum_names<T>().end() }, ", " ) ) );
        target = *opt;
        return true;
    }

    static void toJson( const T& target, Json::Value& json )
    {
        if ( auto s = magic_enum::enum_name( target ); !s.empty() )
            json = std::move( std::string( s ) );
        else
            json = Json::Value();

        // If this value has no name AND the enum type has bitwise operators overloaded, try storing it as a
        // space-separated list (bitwise-or) of several values.
        if ( json.isNull() && HasMinimalBitwiseOps<T> )
        {
            auto mask = Underlying( target );

            json = Json::ValueType::arrayValue;

            // Save known enum entries, sorted by popcount, ascending.
            static const auto sortedEntries = []
            {
                auto entries = magic_enum::enum_entries<T>();
                std::sort(
                    entries.begin(), entries.end(), []( const auto& a, const auto& b )
                    { return std::popcount( Underlying( a.first ) ) < std::popcount( Underlying( b.first ) ); } );
                return entries;
            }();

            // Traverse the known list from large to small masks, to hopefully end up with shorter (and more
            // time-resilient) representation.
            for ( std::size_t i = sortedEntries.size(); i-- > 0; )
            {
                if ( mask == 0 )
                    break; // We're done.

                const auto entryVal = Underlying( sortedEntries[i].first );

                if ( ( mask & entryVal ) == entryVal )
                {
                    json.append( std::string( sortedEntries[i].second ) );
                    mask &= ~entryVal;
                }
            }

            // We've failed, clear the JSON.
            if ( mask != 0 )
                json = Json::Value();
        }

        if ( json.isNull() )
            throw std::runtime_error( MLHELPERS_FMT(
                "Invalid enum value {} of type `{}`.", std::underlying_type_t<T>( target ), typeName<T>() ) );
    }
};

template <typename T, Flags F>
struct TypeConverter<std::optional<T>, F>
{
    using AllowNullJson = void;

    static bool fromJson( std::optional<T>& target, const Json::Value& json )
    {
        if ( json.isNull() )
        {
            target = std::nullopt;
            return true;
        }

        if ( !target )
            target.emplace();

        (deserializeObject<F>)( *target, json ); // The qualified call prevents unwanted ADL.
        return true;
    }

    static void toJson( const std::optional<T>& target, Json::Value& json )
    {
        if ( target )
            json = (serializeObject<F>)( *target ); // The qualified call prevents unwanted ADL.
        else
            json = Json::Value();
    }
};

// Returns true if all members of `T` have `AllowNullJson`.
template <CompositeType T, Flags F>
[[nodiscard]] constexpr bool allCompositeMembersCanBeNull()
{
    return !constexprFor<Composite::numElems<T>>(
        [&]( auto index ) { return !impl::TypeIsOptionalWhenDeserializing<Composite::ElemType<T, index.value>, F>; } );
}

template <typename T, Flags F>
using SerializableFormatFor =
    std::remove_cvref_t<decltype( adl_toSerializableFormat( FlagsParam<F>{}, std::declval<const T&>() ) )>;

template <typename T, Flags F>
concept hasSerializableFormat = requires( T t, const SerializableFormatFor<T, F> f ) {
    requires std::default_initializable<SerializableFormatFor<T, F>>;

    { adl_fromSerializableFormat( FlagsParam<F>{}, t, f ) } -> std::same_as<void>;
};

template <CompositeType T, Flags F>
    requires( !hasSerializableFormat<T, F> )
struct TypeConverter<T, F>
  : MaybeOptionalWhenDeserializing<CompositeTypeWithElemNames<T> && allCompositeMembersCanBeNull<T, F>()>
{
    static bool fromJson( T& target, const Json::Value& json )
    {
        static_assert(
            std::is_same_v<T, typename PrepareTypeForDeserialization<T>::type>,
            "This type is partially const and can't be deserialized." );

        constexpr bool nullIsAllowed = CompositeTypeWithElemNames<T> && allCompositeMembersCanBeNull<T, F>();

        // Handle null.
        // The check should be redundant, since it should be impossible to get to this point with `json == null`
        // if `AllowNullJson` isn't set.
        if constexpr ( nullIsAllowed )
        {
            if ( json.isNull() )
            {
                target = T{};
                return true;
            }
        }

        if ( !( CompositeTypeWithElemNames<T> ? json.isObject() : json.isArray() ) )
            throw std::runtime_error( MLHELPERS_FMT(
                "Incorrect JSON type for {}, expected {}{}.", typeid( T ).name(),
                CompositeTypeWithElemNames<T> ? "an object" : "a list", nullIsAllowed ? " or a null." : "" ) );

        if constexpr ( !CompositeTypeWithElemNames<T> )
        {
            // Not checking size when the names are known, because we can have `std::optional` elements.
            if ( json.size() != Composite::numElems<T> )
                throw std::runtime_error(
                    MLHELPERS_FMT( "Incorrect element count, expected exactly {}.", Composite::numElems<T> ) );
        }

        if constexpr ( !CompositeTypeWithElemNames<T> )
        {
            constexprFor<Composite::numElems<T>>(
                [&]( auto index )
                {
                    constexpr auto i = index.value;
                    try
                    {
                        (deserializeObject<F>)( Composite::elem<i>( target ), json[Json::ArrayIndex( i )] );
                    }
                    catch ( const std::runtime_error& e )
                    {
                        Logs::error( "While parsing element {}: {}", i, e.what() );
                        std::throw_with_nested(
                            std::runtime_error( MLHELPERS_FMT( "While parsing element {}: {}", i, e.what() ) ) );
                    }
                    catch ( ... )
                    {
                        Logs::error( "While parsing element {}", i );
                        std::throw_with_nested( std::runtime_error( MLHELPERS_FMT( "While parsing element {}", i ) ) );
                    }
                } );
        }
        else
        {
            auto unusedMembersVec = json.getMemberNames();
            std::set<std::string, std::less<>> unusedMembers(
                std::make_move_iterator( unusedMembersVec.begin() ),
                std::make_move_iterator( unusedMembersVec.end() ) );

            constexprFor<Composite::numElems<T>>(
                [&]( auto index )
                {
                    constexpr auto i = index.value;
                    auto memberName = Composite::elemName<T, i>().view();

                    try
                    {
                        if constexpr ( bool( F & allowMissingItems ) )
                        {
                            if ( !json.isMember( memberName.data() ) )
                                return;
                        }

                        (deserializeObject<F>)( Composite::elem<i>( target ), json[memberName.data()] );

                        if ( auto it = unusedMembers.find( memberName ); it != unusedMembers.end() )
                            unusedMembers.erase( it ); // Unsure why I can't directly erase a `std::string_view`.
                    }
                    catch ( const std::runtime_error& e )
                    {
                        Logs::error( "While parsing element `{}`: {}", memberName, e.what() );
                        std::throw_with_nested( std::runtime_error(
                            MLHELPERS_FMT( "While parsing element `{}`: {}", memberName, e.what() ) ) );
                    }
                    catch ( ... )
                    {
                        Logs::error( "While parsing element `{}`", memberName );
                        std::throw_with_nested(
                            std::runtime_error( MLHELPERS_FMT( "While parsing element `{}`", memberName ) ) );
                    }
                } );

            if ( !bool( F & Flags::allowUnusedItems ) && !unusedMembers.empty() )
            {
                std::vector<std::string> unusedRepresentation{ unusedMembers.begin(), unusedMembers.end() };
                Logs::error( "Following members are unknown:\n{}", join_strings<char>( unusedRepresentation, ", " ) );
                throw std::runtime_error( MLHELPERS_FMT(
                    "Following members are unknown:\n{}", join_strings<char>( unusedRepresentation, ", " ) ) );
            }
        }
        return true;
    }

    static void toJson( const T& target, Json::Value& json )
    {
        if constexpr ( !CompositeTypeWithElemNames<T> )
        {
            json = Json::ValueType::arrayValue;

            constexprFor<Composite::numElems<T>>(
                [&]( auto index )
                {
                    constexpr auto i = index.value;
                    try
                    {
                        json[Json::ArrayIndex( i )] = (serializeObject<F>)( Composite::elem<i>( target ) );
                    }
                    catch ( const std::runtime_error& e )
                    {
                        std::throw_with_nested(
                            std::runtime_error( MLHELPERS_FMT( "While serializing element {}: {}", i, e.what() ) ) );
                    }
                    catch ( ... )
                    {
                        std::throw_with_nested(
                            std::runtime_error( MLHELPERS_FMT( "While serializing element {}:", i ) ) );
                    }
                } );
        }
        else
        {
            json = Json::ValueType::objectValue;

            // We later set this to false if any element isn't null.
            bool canCollapseToSingleNull = allCompositeMembersCanBeNull<T, F>();

            constexprFor<Composite::numElems<T>>(
                [&]( auto index )
                {
                    constexpr auto i = index.value;

                    auto memberName = Composite::elemName<T, i>().view();

                    try
                    {
                        Json::Value elemJson = (serializeObject<F>)( Composite::elem<i>( target ) );

                        // Don't insert if the member is optional AND is null.
                        if constexpr ( !impl::TypeIsOptionalWhenDeserializing<T, F> || !elemJson.isNull() )
                        {
                            json[memberName.data()] = std::move( elemJson );
                            canCollapseToSingleNull = false;
                        }
                    }
                    catch ( const std::runtime_error& e )
                    {
                        std::throw_with_nested( std::runtime_error(
                            MLHELPERS_FMT( "While serializing element `{}`: {}", memberName, e.what() ) ) );
                    }
                    catch ( ... )
                    {
                        std::throw_with_nested(
                            std::runtime_error( MLHELPERS_FMT( "While serializing element `{}`", memberName ) ) );
                    }
                } );

            // Replace with a single null if possible.
            if ( canCollapseToSingleNull )
                json = Json::ValueType::nullValue;
        }
    }
};

template <typename T>
concept HasPushBack = requires( T t, typename T::value_type v ) { t.push_back( v ); };

template <typename T>
concept HasInsert = requires( T t, typename T::value_type v ) { t.insert( v ); };

// Specialize this to `false_type` to prevent something from being considered a container.
template <typename T, typename = void>
struct CanBeContainer : std::true_type
{};

template <typename T>
concept Container = CanBeContainer<T>::value && requires( T t ) {
    requires std::same_as<decltype( t.begin() ), decltype( t.end() )>;
    typename T::value_type;
    requires HasPushBack<T> || HasInsert<T>;
};

template <typename T, Flags F>
concept AlwaysSerializesToString = requires { typename TypeConverter<T, F>::alwaysSerializesToString; };

// A tuple-like class with two elements, the first one being `std::string`.
template <typename T, Flags F>
concept NameValuePair =
    TupleLike<T> // Don't want to add reflected structures with inheritance here, since the base order can be janky.
    && requires( T t ) {
           requires Composite::numElems<T> == 2;
           requires AlwaysSerializesToString<std::remove_const_t<Composite::ElemType<T, 0>>, F>;
       };

template <Container T, Flags F>
struct TypeConverter<T, F>
{
    static bool fromJson( T& target, const Json::Value& json )
    {
        target = T{}; // Note that `target = {};` would require the type to be copyable, because `{}` can be treated as
        // an `std::initializer_list`.

        using value_type = typename T::value_type;

        // If the element is a name-value pair, try parsing it from an object first, then fall back to an array.
        if constexpr ( NameValuePair<value_type, F> )
        {
            if ( json.isObject() )
            {
                for ( auto it = json.begin(); it != json.end(); ++it )
                {
                    typename PrepareTypeForDeserialization<value_type>::type newElem{};

                    try
                    {
                        (deserializeObject<F>)( Composite::elem<0>( newElem ), it.key() );
                    }
                    catch ( const std::runtime_error& e )
                    {
                        Logs::error(
                            "While parsing the key of element `{}` of an object: {}", it.key().asString(), e.what() );
                        std::throw_with_nested( std::runtime_error( MLHELPERS_FMT(
                            "While parsing the key of element `{}` of an object: {}", it.key().asString(),
                            e.what() ) ) );
                    }
                    catch ( ... )
                    {
                        Logs::error( "While parsing the key of element `{}`", it.key().asString() );
                        std::throw_with_nested( std::runtime_error(
                            MLHELPERS_FMT( "While parsing the key of element `{}`", it.key().asString() ) ) );
                    }

                    try
                    {
                        (deserializeObject<F>)( Composite::elem<1>( newElem ), *it );
                    }
                    catch ( const std::runtime_error& e )
                    {
                        Logs::error(
                            "While parsing the value of element `{}` of an object: {}", it.key().asString(), e.what() );
                        std::throw_with_nested( std::runtime_error( MLHELPERS_FMT(
                            "While parsing the value of element `{}` of an object: {}", it.key().asString(),
                            e.what() ) ) );
                    }
                    catch ( ... )
                    {
                        Logs::error( "While parsing the value of element `{}`", it.key().asString() );
                        std::throw_with_nested( std::runtime_error(
                            MLHELPERS_FMT( "While parsing the value of element `{}`", it.key().asString() ) ) );
                    }

                    if constexpr ( HasPushBack<T> )
                        target.push_back( std::move( newElem ) );
                    else // HasInsert<T>
                        target.insert( std::move( newElem ) );
                }
                return true;
            }
        }

        // Try parsing it as an array.
        if ( !json.isArray() )
            throw std::runtime_error( "Incorrect JSON type, expected a list." );
        for ( Json::ArrayIndex i = 0; i < json.size(); i++ )
        {
            try
            {
                typename PrepareTypeForDeserialization<value_type>::type newElem{};
                JsonReflection::deserializeObject<F>( newElem, json[i] ); // The qualified call prevents unwanted ADL.
                if constexpr ( HasPushBack<T> )
                    target.push_back( std::move( newElem ) );
                else // HasInsert<T>
                    target.insert( std::move( newElem ) );
            }
            catch ( const std::runtime_error& e )
            {
                Logs::error( "While parsing element {} of an array: {}", i, e.what() );
                std::throw_with_nested(
                    std::runtime_error( MLHELPERS_FMT( "While parsing element {} of an array: {}", i, e.what() ) ) );
            }
            catch ( ... )
            {
                Logs::error( "While parsing element {}", i );
                std::throw_with_nested( std::runtime_error( MLHELPERS_FMT( "While parsing element {}", i ) ) );
            }
        }
        return true;
    }

    static void toJson( const T& target, Json::Value& json )
    {
        using value_type = typename T::value_type;

        if constexpr ( NameValuePair<value_type, F> )
        {
            // If possible, serialize as a JSON object, as opposed to an array.
            json = Json::ValueType::objectValue;

            for ( const value_type& elem : target )
            {
                Json::Value keyJson = (serializeObject<F>)( Composite::elem<0>( elem ) );
                if ( !keyJson.isString() )
                    fatalError( "This type promises to always serialize to a string, but here it didn't." );
                std::string key = keyJson.asString();

                const auto& value = Composite::elem<1>( elem );

                try
                {
                    json[key] = (serializeObject<F>)( value );
                }
                catch ( const std::runtime_error& e )
                {
                    std::throw_with_nested( std::runtime_error(
                        MLHELPERS_FMT( "While serializing element `{}` of a container: {}", key, e.what() ) ) );
                }
                catch ( ... )
                {
                    std::throw_with_nested(
                        std::runtime_error( MLHELPERS_FMT( "While serializing element `{}`", key ) ) );
                }
            }
        }
        else
        {
            // Fall back to serializing as a JSON array.
            json = Json::ValueType::arrayValue;

            std::size_t index = 0;
            for ( const value_type& elem : target )
            {
                try
                {
                    json.append( (serializeObject<F>)( elem ) );
                }
                catch ( const std::runtime_error& e )
                {
                    std::throw_with_nested( std::runtime_error(
                        MLHELPERS_FMT( "While serializing element {} of a container: {}", index, e.what() ) ) );
                }
                catch ( ... )
                {
                    std::throw_with_nested(
                        std::runtime_error( MLHELPERS_FMT( "While serializing element {}", index ) ) );
                }

                index++;
            }
        }
    }
};

template <typename... P, Flags F>
struct TypeConverter<std::variant<P...>, F>
{
    // Internal. Returns an `std::array` of pairs of `std::string_view` and lambdas `( std::variant<P...>&, const
    // Json::Value& ) -> void`, sorted by `.first`. Each functions parses the corresponding variant alternative. I
    // wasn't able to put this into a lambda, MSVC bugs galore.
    template <std::size_t... I>
    static auto getFromJsonFuncs( std::index_sequence<I...> )
    {
        std::array ret{ std::pair(
            std::string_view( typeName<P>() ),
            +[]( std::variant<P...>& variant, const Json::Value& json )
            { (deserializeObject<F>)( variant.template emplace<I>(), json ); } )... };
        std::sort( ret.begin(), ret.end() );
        return ret;
    }

    // If the types are not unique, the deserialized index might be inexact.
    static bool fromJson( std::variant<P...>& target, const Json::Value& json )
    {
        static const auto funcs = getFromJsonFuncs( std::make_index_sequence<sizeof...( P )>{} );

        if ( !json.isArray() || json.size() != 2 )
            throw std::runtime_error(
                "Expected a list with exactly two element, the type name and the value respectively." );

        std::string typeName;
        try
        {
            (deserializeObject<F>)( typeName, json[0] );
        }
        catch ( const std::runtime_error& e )
        {
            std::throw_with_nested( std::runtime_error( MLHELPERS_FMT(
                "While parsing the type of the variant (the first element of the pair): {}", e.what() ) ) );
        }
        catch ( ... )
        {
            std::throw_with_nested( std::runtime_error(
                MLHELPERS_FMT( "While parsing the type of the variant (the first element of the pair)" ) ) );
        }

        auto it = std::partition_point(
            funcs.begin(), funcs.end(), [&]( const auto& pair ) { return pair.first < typeName; } );
        if ( it == funcs.end() || it->first != typeName )
        {
            std::string availTypes;
            for ( const auto& pair : funcs )
            {
                availTypes += "\n- ";
                availTypes += pair.first;
            }
            throw std::runtime_error( "Invalid variant type, expected one of:" + availTypes );
        }

        try
        {
            it->second( target, json[1] );
        }
        catch ( const std::runtime_error& e )
        {
            std::throw_with_nested( std::runtime_error( MLHELPERS_FMT(
                "While parsing the value of the variant (the second element of the pair): {}", e.what() ) ) );
        }
        catch ( ... )
        {
            std::throw_with_nested( std::runtime_error(
                MLHELPERS_FMT( "While parsing the value of the variant (the second element of the pair)" ) ) );
        }

        return true;
    }

    static void toJson( const std::variant<P...>& target, Json::Value& json )
    {
        if ( target.valueless_by_exception() )
            throw std::runtime_error( "Can't serialize a valueless-by-exception variant." );

        static const std::string_view typeNames[] = { typeName<P>()... };

        json = Json::ValueType::arrayValue;

        json.append( std::string( typeNames[target.index()] ) );
        std::visit( [&]( const auto& elem ) { json.append( (serializeObject<F>)( elem ) ); }, target );
    }
};

inline void adl_fromSerializableFormat() // Dummy ADL target.
{}
inline void adl_toSerializableFormat() // Dummy ADL target.
{}

template <typename T, Flags F>
    requires hasSerializableFormat<T, F>
struct TypeConverter<T, F>
  : MaybeOptionalWhenDeserializing<TypeIsOptionalWhenDeserializing<SerializableFormatFor<T, F>, F>>
{
    static bool fromJson( T& target, const Json::Value& json )
    {
        SerializableFormatFor<T, F> proxy{};
        (deserializeObject<F>)( proxy, json );
        adl_fromSerializableFormat( FlagsParam<F>{}, target, std::move( proxy ) );
        return true;
    }

    static void toJson( const T& target, Json::Value& json )
    {
        json = (serializeObject<F>)( adl_toSerializableFormat( FlagsParam<F>{}, target ) );
    }
};

} // namespace MLHelpers::JsonReflection::impl

namespace std::filesystem // std::filesystem::path
{
#ifdef __GLIBCXX__
inline namespace __cxx11
{
class path;
}
#else
class path;
#endif

template <std::same_as<path> T>
void adl_fromSerializableFormat( std::nullptr_t, T& object, const std::string& proxy )
{
    object = PathUtils::stringToPath( proxy );
}

template <std::same_as<path> T>
std::string adl_toSerializableFormat( std::nullptr_t, const T& object )
{
    return PathUtils::pathToString( object );
}
} // namespace std::filesystem

namespace MR // MR::Id (Includes `MR::VertId`, `MR::EdgeId`, and so on.)
{
template <typename T>
int adl_toSerializableFormat( std::nullptr_t, const MR::Id<T>& object )
{
    return object;
}
template <typename T>
void adl_fromSerializableFormat( std::nullptr_t, MR::Id<T>& object, int proxy )
{
    object = MR::Id<T>( proxy );
}
} // namespace MR

namespace MR // MR::Viewport{Id,Mask}
{
class ViewportId;
class ViewportMask;

template <MLHelpers::sameAsOneOf<ViewportId, ViewportMask> T>
unsigned int adl_toSerializableFormat( std::nullptr_t, const T& object )
{
    return object.value();
}
template <MLHelpers::sameAsOneOf<ViewportId, ViewportMask> T>
void adl_fromSerializableFormat( std::nullptr_t, T& object, unsigned int proxy )
{
    object = T( proxy );
}
} // namespace MR

namespace boost // boost::dynamic_bitset to base64
{
// The format is `[numBits, "base64-string"]`.
// If the string is prefixed with `z:`, the bytes are assumed to be compressed using zlib.

template <typename Block, typename Allocator>
class dynamic_bitset;

namespace ImplMLHelpers
{
// ZLIB-compressed bitsets are prefixed with this.
constexpr std::string_view compressedPrefix = "z:";
} // namespace ImplMLHelpers

template <typename Block, typename Allocator>
std::pair<std::size_t, std::string> adl_toSerializableFormat(
    std::nullptr_t, const dynamic_bitset<Block, Allocator>& object )
{
    // Use ZLIB compression if bitset contains more bytes than this value.
    constexpr std::size_t compressionThresholdBytes = 128;

    // Convert bitset to a block vector.
    std::vector<Block> bitsetBlocks;
    bitsetBlocks.reserve( object.num_blocks() );
    to_block_range( object, std::back_inserter( bitsetBlocks ) );

    // Get a byte pointer and counter from the vector.
    auto bitsetBytes = reinterpret_cast<const std::uint8_t*>( bitsetBlocks.data() );
    std::size_t bitsetByteCount = ( object.size() + 7 ) / 8;
    if ( bitsetByteCount > bitsetBlocks.size() * sizeof( Block ) )
        throw std::runtime_error(
            "Internal error: Unable to serialize bitset: Byte array returned by Boost is too short." );

    // Decide if we should compress or not.
    if ( bitsetByteCount <= compressionThresholdBytes )
    {
        // No compression.
        // Convert to base64 right away.
        std::string encodedStr( MLHelpers::Base64::encodeBufSize( bitsetByteCount ), '\0' );
        MLHelpers::Base64::encode( bitsetBytes, bitsetByteCount, encodedStr.data() );
        return { object.size(), std::move( encodedStr ) };
    }
    else
    {
        // Use compression.
        // Compress with ZLIB first.
        std::vector<std::uint8_t> compressedBytes( MLHelpers::ZlibCompression::compressMaxBufSize( bitsetByteCount ) );
        std::size_t compressedByteCount =
            MLHelpers::ZlibCompression::compress( bitsetBytes, bitsetByteCount, compressedBytes.data() );
        // Convert to base64.
        std::string encodedStr( ImplMLHelpers::compressedPrefix );
        encodedStr.resize( encodedStr.size() + MLHelpers::Base64::encodeBufSize( compressedByteCount ) );
        MLHelpers::Base64::encode(
            compressedBytes.data(), compressedByteCount, encodedStr.data() + ImplMLHelpers::compressedPrefix.size() );
        return { object.size(), std::move( encodedStr ) };
    }
}

template <typename Block, typename Allocator>
void adl_fromSerializableFormat(
    std::nullptr_t, dynamic_bitset<Block, Allocator>& object, const std::pair<std::size_t, std::string>& proxy )
{
    const auto& [bitsetSizeBits, sourceString] = proxy;
    std::size_t bitsetSizeBytes = ( bitsetSizeBits + 7 ) / 8;

    // Will construct the bitset from this array.
    std::vector<Block> blocks( ( bitsetSizeBytes + sizeof( Block ) - 1 ) / sizeof( Block ) );

    // Uncompress the data if needed.
    if ( !sourceString.starts_with( ImplMLHelpers::compressedPrefix ) )
    {
        // Not compressed.
        // Decode from base64 into the array of blocks.
        if ( MLHelpers::Base64::decodeBufSize( sourceString.size() ) != bitsetSizeBytes )
            throw std::runtime_error(
                "Unable to deserialize bitset: The bit count doesn't match the length of the base64 string." );
        MLHelpers::Base64::decode(
            sourceString.c_str(), sourceString.size(), reinterpret_cast<std::uint8_t*>( blocks.data() ) );
    }
    else
    {
        // Compressed.
        // Decode from base64 into a temporary array.
        std::vector<std::uint8_t> compressedBytes(
            MLHelpers::Base64::decodeBufSize( sourceString.size() - ImplMLHelpers::compressedPrefix.size() ) );
        MLHelpers::Base64::decode(
            sourceString.data() + ImplMLHelpers::compressedPrefix.size(),
            sourceString.size() - ImplMLHelpers::compressedPrefix.size(), compressedBytes.data() );

        // Uncompress into the array of blocks.
        MLHelpers::ZlibCompression::uncompress(
            compressedBytes.data(), compressedBytes.size(), reinterpret_cast<std::uint8_t*>( blocks.data() ),
            bitsetSizeBytes );
    }

    // Create the bitset from the block array.
    constexpr std::size_t bitsPerBlock = sizeof( Block ) * 8;
    std::size_t bitsInLastBlock = bitsetSizeBits % bitsPerBlock;
    if ( bitsInLastBlock != 0 && blocks.back() & ( ~Block{} << bitsInLastBlock ) )
        throw std::runtime_error( "Unable to deserialize bitset: There are unused bits at the end of the last byte." );
    object.resize( bitsetSizeBits );
    from_block_range( blocks.begin(), blocks.end(), object );
}

} // namespace boost

namespace tl // tl::expected
{
template <typename T, typename E>
class expected;
template <typename E>
class unexpected;
} // namespace tl
template <typename T, typename E, MLHelpers::JsonReflection::Flags F>
struct MLHelpers::JsonReflection::impl::TypeConverter<tl::expected<T, E>, F>
{
    static bool fromJson( tl::expected<T, E>& target, const Json::Value& json )
    {
        if ( !json.isObject() )
            throw std::runtime_error( "Expected a JSON object, with two fields: `error` (bool) and `value`." );

        auto members = json.getMemberNames();
        std::sort( members.begin(), members.end() );
        if ( members != std::vector<std::string>{ "error", "value" } )
            throw std::runtime_error( "Expected two fields: `error` (bool) and `value`." );

        const Json::Value& errorFlagJson = json["error"];
        if ( !errorFlagJson.isBool() )
            throw std::runtime_error( "Expected `error` to be a boolean." );

        const Json::Value& valueJson = json["value"];

        if ( errorFlagJson.asBool() )
        {
            target = tl::unexpected<E>( E{} );
            (deserializeObject<F>)( target.error(), valueJson );
        }
        else
        {
            if constexpr ( !std::is_void_v<T> )
            {
                target.emplace();
                (deserializeObject<F>)( target.value(), valueJson );
            }
            else
            {
                target = {};
                if ( !valueJson.isNull() )
                    throw std::runtime_error( "Expected `value` to be null, since the type is `void`." );
            }
        }
        return true;
    }

    static void toJson( const tl::expected<T, E>& target, Json::Value& json )
    {
        json = Json::ValueType::objectValue;
        json["error"] = !target.has_value();
        if ( target.has_value() )
        {
            if constexpr ( std::is_void_v<T> )
                json = Json::nullValue;
            else
                json = (serializeObject<F>)( target.value() );
        }
        else
        {
            json = (serializeObject<F>)( target.error() );
        }
    }
};

// custom serializers/deserializers
namespace MR
{

// MR::[Tagged]BitSet
UTILS_API std::pair<std::size_t, std::string> adl_toSerializableFormat( std::nullptr_t, const BitSet& object );
UTILS_API void adl_fromSerializableFormat(
    std::nullptr_t, BitSet& object, const std::pair<std::size_t, std::string>& proxy );

template <typename T>
std::pair<std::size_t, std::string> adl_toSerializableFormat( std::nullptr_t, const TaggedBitSet<T>& object )
{
    return adl_toSerializableFormat(
        MLHelpers::JsonReflection::FlagsParam<MLHelpers::JsonReflection::none>{},
        static_cast<const BitSet&>( object ) );
}

template <typename T>
void adl_fromSerializableFormat(
    std::nullptr_t, TaggedBitSet<T>& object, const std::pair<std::size_t, std::string>& proxy )
{
    adl_fromSerializableFormat(
        MLHelpers::JsonReflection::FlagsParam<MLHelpers::JsonReflection::none>{}, static_cast<BitSet&>( object ),
        proxy );
}

// MR::Color
UTILS_API std::vector<uint8_t> adl_toSerializableFormat( std::nullptr_t, const MR::Color& object );
UTILS_API void adl_fromSerializableFormat( std::nullptr_t, MR::Color& object, const std::vector<uint8_t>& proxy );

} // namespace MR
