#pragma once
#include "exports.h"

#include "Utils/ConstexprString.h"
#include "Utils/FatalErrors.h"
#include "Utils/GeneralMacros.h"
#include "Utils/JsonReflections.h"
#include "Utils/MetaprogrammingHelpers.h"
#include "Utils/ReflectedStructuresCompositeTraits.h"

/* HOW TO USE CONFIG
 *
 * Use `getConfig()` to read a value:
 *     std::cout << getConfig<int, "foo">() << '\n'; // NOTE: Don't save the result anywhere, because it can be changed
 * at runtime. Use `.` in the name to access nested values: std::cout << getConfig<int, "foo.bar.baz">() << '\n';
 *
 * Limitation: everywhere in the program you must use the same type when accessing a field.
 *
 * See comments in `json_conversion.h` for what types are supported.
 * In short, it supports strings, numbers, booleans, standard containers, tuples, pairs, `std::optional`s,
 * and custom classes (if they have the `MLHELPERS_REFLECTED` macro in them), and more.
 *
 * You can change the config fields at runtime, but the changes won't be serialized. Example:
 *     GlobalConfig::modifyValue<int>( "foo.bar.baz", 42 );
 *
 * See the bottom of this file for more functions.
 */

namespace MLHelpers
{
namespace GlobalConfig
{
enum class JsonFlags
{
    none = 0,
    // Allow applying incomplete JSONs.
    allowPartialUpdate = 1 << 0,
};
using enum JsonFlags;
MLHELPERS_MAKE_FLAG_OPERATORS( JsonFlags )

}; // namespace GlobalConfig

namespace impl::Config
{
// Find a JSON field by name.
[[nodiscard]] SETTINGS_API const Json::Value& findJsonField(
    const Json::Value& json, std::string name /*with trailing dot*/ );

enum class ObjectAccessFlags
{
    none = 0,
    ignoreMissingFields = 1 << 0,
};
MLHELPERS_MAKE_FLAG_OPERATORS( ObjectAccessFlags )

struct ObjectAccessResult
{
    void* ptr = nullptr;
    std::type_index type = typeid( void );
};

struct TypedPointer
{
    std::type_index type;
    const void* value = nullptr;
};
struct JsonWithFlags
{
    const Json::Value* json = nullptr;
    GlobalConfig::JsonFlags flags = GlobalConfig::JsonFlags::none;
};

using TypedPointerOrJsonOpt = std::variant<std::monostate, TypedPointer, JsonWithFlags>;

// Modifies an object or its member (identified by the `name`), returns the information about it.
// Throws on failure, can return null only if `ignoreMissingFields` is used.
// If `value` or `object` is null, just returns the target value and type.
// `value` can hold a `TypedPointer` with a null `.value`, then verifies that `.type` matches the actual type.
template <typename T>
std::optional<ObjectAccessResult> modifyObjectOrMember(
    T* object, std::string_view name /*needs trailing `.`*/, TypedPointerOrJsonOpt value, ObjectAccessFlags flags )
{
    // If no member name is specified, change the whole object.
    if ( name.size() == 0 )
    {
        ObjectAccessResult ret = { object, typeid( T ) };

        std::visit(
            overload{
                []( std::monostate ) {},
                [&]( const TypedPointer& typedPtr )
                {
                    if ( ret.type != typedPtr.type )
                    {
                        throw std::runtime_error( MLHELPERS_FMT(
                            "Expected type `{}` but got `{}`.", ret.type.name(), typedPtr.type.name() ) );
                    }

                    if ( object && typedPtr.value )
                        *object = *reinterpret_cast<const T*>( typedPtr.value );
                },
                [&]( const JsonWithFlags& jsonWithFlags )
                {
                    if ( object && jsonWithFlags.json )
                    {
                        if ( bool( jsonWithFlags.flags & GlobalConfig::allowPartialUpdate ) )
                            JsonReflection::deserializeObject<JsonReflection::allowMissingItems>(
                                *object, *jsonWithFlags.json );
                        else
                            JsonReflection::deserializeObject<JsonReflection::none>( *object, *jsonWithFlags.json );
                    }
                } },
            value );

        return ret;
    }

    if constexpr ( CompositeTypeWithElemNames<T> )
    {
        std::optional<ObjectAccessResult> ret;
        bool ok = constexprFor<Composite::numElems<T>>(
            [&]( auto index )
            {
                constexpr auto i = index.value;
                std::string_view memberName = Composite::elemName<T, i>().view();
                if ( name.size() > memberName.size() && name.starts_with( memberName ) &&
                     name[memberName.size()] == '.' )
                {
                    ret = Config::modifyObjectOrMember(
                        object ? &Composite::elem<i>( *object ) : nullptr, name.substr( memberName.size() + 1 ), value,
                        flags );
                    return true;
                }
                return false;
            } );
        if ( !ok )
        {
            if ( bool( flags & ObjectAccessFlags::ignoreMissingFields ) )
                return {};
            throw std::runtime_error( MLHELPERS_FMT(
                "Type `{}` has no member `{}`.", typeid( T ).name(), name.substr( 0, name.find_first_of( '.' ) ) ) );
        }
        return ret;
    }
    else
    {
        if ( bool( flags & ObjectAccessFlags::ignoreMissingFields ) )
            return {};
        throw std::runtime_error( MLHELPERS_FMT(
            "Attempt to set a member `{}` in something that is not a composite type.",
            name.substr( 0, name.find_first_of( '.' ) ) ) );
    }
}

// A base class for a single field in the config.
struct Item
{
    template <typename T>
    [[nodiscard]] T& getValue()
    {
        if ( std::type_index( typeid( T ) ) != getType() )
            throw std::runtime_error( MLHELPERS_FMT(
                "Internal error: config item type mismatch: `{}` vs `{}`.", typeid( T ).name(), getType().name() ) );
        return *reinterpret_cast<T*>( getValueVoidPtr() );
    }

    virtual std::type_index getType() const = 0;
    virtual void* getValueVoidPtr() = 0;
    // Throws if `newValue.type` doesn't match.
    virtual void setFromTypedPtr( TypedPointer newValue ) = 0;
    virtual void deserialize( const Json::Value& json ) = 0;
    // If `newValue` is null, merely verifies that the field has the correct type.
    virtual std::optional<ObjectAccessResult> modify(
        std::string_view name /*needs trailing `.`*/, TypedPointerOrJsonOpt value, ObjectAccessFlags flags ) = 0;
    virtual std::unique_ptr<Item> makeEmptyItemOfSameType() const = 0;
    virtual void moveValueFrom( Item& other ) = 0;
    virtual ~Item() {}
};

// Implementation of `Item` for a specific type.
template <typename T>
struct TypedItem : Item
{
    static_assert( !std::is_const_v<T> && !std::is_volatile_v<T>, "The type must be cv-unqualified." );
    static_assert(
        std::is_object_v<T>, "The type must be an object type (non-reference, non-function, and non-void)." );

    T value{};

    TypedItem() = default;
    TypedItem( T value ) : value( std::move( value ) ) {}

    std::type_index getType() const override { return typeid( T ); }

    void* getValueVoidPtr() override { return &value; }

    void setFromTypedPtr( TypedPointer newValue ) override
    {
        if ( newValue.type != typeid( T ) )
            throw std::runtime_error( MLHELPERS_FMT(
                "Internal error: Type mismatch: Expected `{}` but got `{}`.", typeid( T ).name(),
                newValue.type.name() ) );
        value = *reinterpret_cast<const T*>( newValue.value );
    }

    void deserialize( const Json::Value& json ) override { return JsonReflection::deserializeObject( value, json ); }

    std::optional<ObjectAccessResult> modify(
        std::string_view name /*needs trailing `.`*/, TypedPointerOrJsonOpt newValue, ObjectAccessFlags flags ) override
    {
        return modifyObjectOrMember( &value, name, newValue, flags );
    }

    std::unique_ptr<Item> makeEmptyItemOfSameType() const override { return std::make_unique<TypedItem<T>>(); }

    void moveValueFrom( Item& other ) override { value = std::move( dynamic_cast<TypedItem&>( other ).value ); }
};

// At least now, we rely on `std::map` never invalidating references.
// The keys must have trailing dots, and we rely on children keys being ordered right after their parents.
using ItemMap = std::map<std::string, std::unique_ptr<Item>, std::less<>>;

struct GlobalState
{
    bool finalized = false;
    ItemMap items;
};
// The singleton the stores the config.
[[nodiscard]] SETTINGS_API GlobalState& getGlobalState();

inline constexpr char doubleDot[] = "..";

// Instantiating the `dummy` member variable of this class registers a new config field.
template <typename T, ConstexprString Name>
struct RegisterItem
{
    static_assert(
        Name.size > 0 && Name.str[0] != '.' && Name.str[Name.size - 1] != '.' &&
            std::search( Name.str, Name.str + Name.size, doubleDot, doubleDot + 2 ) == Name.str + Name.size,
        "Invalid key format. It must not begin or end with a dot, and must not contain consecutive dots." );

    [[maybe_unused]] inline static const std::nullptr_t dummy = []
    {
        GlobalState& state = getGlobalState();
        if ( state.finalized )
            fatalError(
                "Internal error: attempt to register a config key after the keys were finalized." ); // This should
                                                                                                     // never happen.

        std::string nameWithDot = Name.str;
        nameWithDot += '.';

        auto it = state.items.find( nameWithDot );
        bool alreadyExists = it != state.items.end();
        if ( !alreadyExists )
            it = state.items.try_emplace( nameWithDot, std::make_unique<TypedItem<T>>() ).first;
        Item& item = *it->second;
        if ( alreadyExists && item.getType() != std::type_index( typeid( T ) ) )
            fatalError( MLHELPERS_FMT(

                "Invalid usage of config in the code:\nType mismatch for config item `{}`:\n`{}`\nvs\n`{}`.", Name.str,
                item.getType().name(), typeid( T ).name() ) );
        return nullptr;
    }();
};

// Raises an error if the config is not finalized yet, or if there's no item with this key.
// The passed flags are OR-ed with any existing flags.
[[nodiscard]] SETTINGS_API Item& getItemState( std::string name );

// Modifies or inspects the config.
// If `newValue` is not null, writes it to the config. Throws if something wents wrong, shouldn't return null.
// If `newValue` is null, determines the type of the config field. Shouldn't throw, returns null if no such field.
// You MUST NOT `const_cast` the `.ptr` in the result, because there can be several copies of the value.
SETTINGS_API std::optional<TypedPointer> modifyConfigValue(
    std::string_view name /*with trailing dot*/, TypedPointerOrJsonOpt newValue );
} // namespace impl::Config

// Returns a single field from the config.
// Example usage:
//     int x = getConfig<int, "foo.bar">();
template <typename T, ConstexprString Name>
[[nodiscard]] const T& getConfig() noexcept(
    ( void( ValueTag<&impl::Config::RegisterItem<T, Name>::dummy>{} ), false ) )
{
    static const void* const volatile registration = &impl::Config::RegisterItem<T, Name>::dummy;
    static_cast<void>( registration );
    static const T& value = impl::Config::getItemState( Name.str ).template getValue<T>();
    return value;
}

namespace impl::Config
{
template <ConstexprString Name>
struct GetConfigHelper
{
    GetConfigHelper() = default;
    GetConfigHelper( const GetConfigHelper& ) = delete;
    GetConfigHelper& operator=( const GetConfigHelper& ) = delete;

    template <typename T>
    [[nodiscard]] operator const T&() &&
    {
        return (getConfig<T, Name>)(); // Extra parentheses prevent unwanted ADL.
    }
};
} // namespace impl::Config

// An overload of `getConfig()` that automatically guesses the type based on the context.
// Example:
//     int x = getConfig<"foo.bar">();
template <ConstexprString Name>
[[nodiscard]] impl::Config::GetConfigHelper<Name> getConfig()
{
    return {};
}

// Extra functions related to config.
namespace GlobalConfig
{
// Returns the type of the config field with the specified name.
// Returns null if there is no such field. Normally shouldn't throw.
// The return value is affected solely by how the config is used from the code, not by its actual contents.
[[nodiscard]] SETTINGS_API std::optional<std::type_index> getValueTypeOpt( std::string name );

// NOTE: You probably want `getConfig()` instead of this function.
// Returns a field by its name. Throws if no such field or if the type is wrong.
// The field must be already registered using `getConfig()`.
template <typename T>
[[nodiscard]] const T& dynamicallyFindValueByName( std::string name )
{
    try
    {
        auto opt = impl::Config::modifyConfigValue( std::move( name ) + ".", {} );
        if ( !opt )
            throw std::runtime_error( "No such object." );
        if ( opt->type != typeid( T ) )
            throw std::runtime_error( MLHELPERS_FMT(
                "Type mismatch: requested `{}` but found `{}`.", typeid( T ).name(), opt->type.name() ) );
        return *reinterpret_cast<const T*>( opt->value );
    }
    catch ( ... )
    {
        std::throw_with_nested( std::runtime_error( "When dynamically looking up `{}` in the config:" ) );
    }
}

// Modifies a single field in the config.
// The changes are not saved to the disk, and are visible only at runtime, until the program is closed.
// `type_identity_t` disables the deduction of `T`, for safety.
template <typename T>
void modifyValue( std::string name, std::type_identity_t<T> value )
{
    impl::Config::modifyConfigValue(
        std::move( name ) + ".", impl::Config::TypedPointer{ .type = typeid( T ), .value = &value } );
}
// Same, but the value is deserialized from JSON.
SETTINGS_API void modifyValueAsJson( std::string name, const Json::Value& json, JsonFlags flags = JsonFlags::none );
// Same, but the value is deserialized from JSON string.
SETTINGS_API void modifyValueAsJsonString(
    std::string name, std::string jsonString, JsonFlags flags = JsonFlags::none );

// Describes a single config file, with some extra information.
struct Source
{
    std::filesystem::path path;
    bool detectUnusedFields = true;

    // If true, this file may bring fields the files before it lack. Otherwise it only overrides what they have,
    // and a field the code reads and they lack makes the loading throw.
    bool mayAddFields = false;

    Source( std::filesystem::path path, bool detectUnusedFields = true, bool mayAddFields = false )
      : path( std::move( path ) ), detectUnusedFields( detectUnusedFields ), mayAddFields( mayAddFields )
    {}
};

// Verifies that the code uses the config correctly. Throws on failure.
// Must be called after entering `main()`.
// Calling this more than once makes no sense. `loadFromJson()` calls this automatically if it wasn't done before.
SETTINGS_API void validateUsage();

struct JsonLoadResults
{
    // If not null, the combined input JSON is copied to this.
    Json::Value* combinedJson = nullptr;

    // When writing to `combinedJson`, remove unused fields, if any.
    bool removeUnusedFieldsFromCombinedJson = false;

    // If true, only parse and validate the config; don't commit any values to the global state.
    bool dryRun = false;
};

// Loads the global config from the files specified in `filePaths`.
// If `prefix` is specified, only the fields with this prefix are updated.
// The prefix is a dot-separated list of names, without a trailing dot.
// To guarantee that all fields are loaded, this function must be called
//     at least once with empty prefix and a non-empty list of paths.
// Note that the specified files must always contain all fields with the specified prefix, and that a field is added
//     only by the first of them and by those with `Source::mayAddFields`.
// Throws on failure, and doesn't change any fields in that case.
SETTINGS_API void loadFromJson(
    const std::vector<Source>& filePaths, std::string prefix = "", const JsonLoadResults& results = {} );

// Why loadFromJson cannot parse the file at `path` - its syntax, or a root that is no object - or empty when it can.
// Reports instead of throwing - wasm catches nothing, so a file from outside is checked by it before it is loaded -
// save for what jsoncpp itself throws on, such as nesting deeper than its stack limit
[[nodiscard]] SETTINGS_API std::string jsonFileError( const std::filesystem::path& path );
} // namespace GlobalConfig

} // namespace MLHelpers
