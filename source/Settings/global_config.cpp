#include "global_config.h"

namespace MLHelpers
{
[[nodiscard]] static std::string_view removeTrailingDot( std::string_view str )
{
    if ( str.empty() )
        return {};
    if ( str.back() != '.' )
        fatalError( "Internal error: A string doesn't end with a dot." );
    str.remove_suffix( 1 );

    return str;
}

[[nodiscard]] static const Json::CharReaderBuilder& getJsonReaderBuilder()
{
    static const auto readerBuilder = []
    {
        Json::CharReaderBuilder ret;
        ret["allowComments"] = true;
        ret["allowTrailingCommas"] = true;
        ret["failIfExtra"] = true;
        return ret;
    }();
    return readerBuilder;
}

// Why file does not open or parse, or empty with its json in `json`. Reports instead of throwing
[[nodiscard]] static std::string parseJsonFile( const std::filesystem::path& path, Json::Value& json )
{
    std::ifstream inputStream( path );
    if ( !inputStream )
        return "Unable to open file";
    std::string errors;
    if ( !Json::parseFromStream( getJsonReaderBuilder(), inputStream, &json, &errors ) )
        return "Unable to parse file:\n" + errors;
    return {};
}

// Whether `json` has the field at `path`, dot-separated, with or without a trailing dot
[[nodiscard]] static bool hasJsonField( const Json::Value& json, std::string_view path )
{
    const Json::Value* current = &json;
    while ( !path.empty() )
    {
        const std::string key( path.substr( 0, path.find( '.' ) ) );
        if ( !current->isObject() || !current->isMember( key ) )
            return false;
        current = &( *current )[key];
        path.remove_prefix( std::min( path.size(), key.size() + 1 ) );
    }
    return true;
}

namespace impl::Config
{
const Json::Value& findJsonField( const Json::Value& json, std::string name )
{
    if ( !name.empty() && name.back() != '.' )
        fatalError( "Internal error: Field name must end with a dot." );
    const Json::Value* subJson = &json;
    std::size_t keyStart = 0;
    for ( std::size_t i = 0; i < name.size(); i++ )
    {
        if ( name[i] == '.' )
        {
            name[i] = '\0';

            subJson = &( *subJson )[name.c_str() + keyStart];
            // Note that we don't check if `subJson` is null here.
            // Sometimes null json is valid, e.g. when the field is `std::optional`.
            // It's up to the deserializer to check.

            keyStart = i + 1;
        }
    }
    return *subJson;
}

GlobalState& getGlobalState()
{
    static GlobalState ret; // This is wrapped in a function to prevent the static init order fiasco.
    return ret;
}

Item& getItemState( std::string name )
{
    name += '.';
    impl::Config::GlobalState& state = impl::Config::getGlobalState();
    if ( !state.finalized )
        fatalError( "Attempt to access the config before it's loaded." );
    auto it = state.items.find( name );
    if ( it == state.items.end() )
        fatalError( MLHELPERS_FMT(
            "Internal error: key `{}` is not in the config.",
            name ) ); // This should never happen, since we validate the config when loading it.
    return *it->second;
}

std::optional<TypedPointer> modifyConfigValue(
    std::string_view name /*with trailing dot*/, TypedPointerOrJsonOpt newValue )
{
    impl::Config::GlobalState& state = impl::Config::getGlobalState();
    if ( !state.finalized )
        fatalError( "Attempt to access the config before it's loaded." );

    // Sanitize `newValue`.
    std::visit(
        overload{
            []( std::monostate ) {},
            [&]( const TypedPointer& typedPtr )
            {
                if ( !typedPtr.value )
                    newValue = {};
            },
            [&]( const JsonWithFlags& jsonWithFlags )
            {
                if ( !jsonWithFlags.json )
                    newValue = {};
            } },
        newValue );

    std::optional<TypedPointer> ret;
    ItemMap::value_type* targetOrClosestParent = nullptr; // The target item, or its closest (most nested) parent.

    auto it = state.items.upper_bound( name );
    auto itCopy = it;

    // Modify the item itself, and any of its parents.
    if ( it != state.items.begin() )
    {
        while ( true )
        {
            it--;
            if ( !name.starts_with( it->first ) )
                break;
            if ( auto result = it->second->modify(
                     std::string_view( name.begin() + it->first.size(), name.end() ), newValue,
                     ObjectAccessFlags::none ) )
            {
                if ( !ret )
                {
                    ret = TypedPointer{ .type = result->type, .value = result->ptr };
                    targetOrClosestParent = &*it;

                    if ( std::holds_alternative<std::monostate>( newValue ) )
                        return ret; // If this is a value query, might as well stop now.

                    // If the source is a JSON, replace it with a typed pointer to the object that we just deserialized,
                    // to avoid repeated deserialization for performance reasons.
                    if ( std::holds_alternative<JsonWithFlags>( newValue ) )
                        newValue = *ret;
                }
            }
            if ( it == state.items.begin() )
                break;
        }
    }

    // Complain if nothing was found.
    // Note that we do it here, before checking for children.
    // That's because modifying the children alone is most probably a mistake.
    if ( !ret && !std::holds_alternative<std::monostate>( newValue ) )
        throw std::runtime_error( MLHELPERS_FMT( "No object named `{}` in the config.", removeTrailingDot( name ) ) );

    // Modify the children.
    if ( !std::holds_alternative<std::monostate>( newValue ) )
    {
        it = itCopy;
        while ( it != state.items.end() )
        {
            if ( !it->first.starts_with( name ) )
                break;

            if ( targetOrClosestParent )
            {
                if ( auto result = targetOrClosestParent->second->modify(
                         it->first.substr( targetOrClosestParent->first.size() ),
                         TypedPointer{ .type = it->second->getType() }, ObjectAccessFlags::none ) )
                {
                    if ( result )
                        it->second->setFromTypedPtr( TypedPointer{ .type = result->type, .value = result->ptr } );
                }
            }

            it++;
        }
    }

    return ret;
}
} // namespace impl::Config

std::optional<std::type_index> GlobalConfig::getValueTypeOpt( std::string name )
{
    auto opt = impl::Config::modifyConfigValue( std::move( name ) + ".", {} );
    return opt ? std::optional( opt->type ) : std::nullopt;
}

void GlobalConfig::modifyValueAsJson( std::string name, const Json::Value& json, JsonFlags flags )
{
    impl::Config::modifyConfigValue(
        std::move( name ) += ".", impl::Config::JsonWithFlags{ .json = &json, .flags = flags } );
}

void GlobalConfig::modifyValueAsJsonString( std::string name, std::string jsonString, JsonFlags flags )
{
    std::istringstream ss( std::move( jsonString ) );
    std::string errors;
    Json::Value json;
    if ( !Json::parseFromStream( getJsonReaderBuilder(), ss, &json, &errors ) )
        throw std::runtime_error( std::runtime_error( MLHELPERS_FMT( "Unable to deserialize JSON:\n{}", errors ) ) );
    modifyValueAsJson( std::move( name ), json, flags );
}

std::string GlobalConfig::jsonFileError( const std::filesystem::path& path )
{
    Json::Value json;
    if ( auto error = parseJsonFile( path, json ); !error.empty() )
        return error;
    // loadFromJson asks root for its members, and jsoncpp throws for anything but object
    return json.isObject() ? std::string() : std::string( "Root of file is not an object" );
}

void GlobalConfig::validateUsage()
{
    [[maybe_unused]] static std::nullptr_t once = []
    {
        impl::Config::GlobalState& state = impl::Config::getGlobalState();
        if ( state.finalized )
            fatalError( "Internal error in `GlobalConfig::validateUsage`: Global state already finalized." );

        MLHELPERS_FINALLY_ON_SUCCESS( state.finalized = true; );

        try
        {
            // If both an object and its child were explicitly requested, make sure the reflected member type in the
            // parent matches the requested type of the child. If the parent doesn't reflect such field, we don't do
            // anything.
            std::vector<const impl::Config::ItemMap::value_type*> stack;
            for ( const auto& item : state.items )
            {
                for ( std::size_t i = stack.size(); i-- > 0; )
                {
                    if ( !item.first.starts_with( stack[i]->first ) )
                    {
                        stack.pop_back();
                        continue;
                    }

                    try
                    {
                        stack[i]->second->modify(
                            item.first.substr( stack[i]->first.size() ),
                            impl::Config::TypedPointer{ .type = item.second->getType() },
                            impl::Config::ObjectAccessFlags::ignoreMissingFields );
                    }
                    catch ( const std::runtime_error& e )
                    {
                        std::throw_with_nested(
                            std::runtime_error( MLHELPERS_FMT(
                                "While validating the item `{}` against the corresponding member of item `{}`: {}",
                                removeTrailingDot( item.first ), removeTrailingDot( stack[i]->first ), e.what() ) ) );
                    }
                    catch ( ... )
                    {
                        std::throw_with_nested(
                            std::runtime_error( MLHELPERS_FMT(
                                "While validating the item `{}` against the corresponding member of item `{}`:",
                                removeTrailingDot( item.first ), removeTrailingDot( stack[i]->first ) ) ) );
                    }
                    break;
                }
                stack.push_back( &item );
            }
        }
        catch ( const std::runtime_error& e )
        {
            std::throw_with_nested(
                std::runtime_error(
                    MLHELPERS_FMT( "While validating the usage of config in the code: {}", e.what() ) ) );
        }
        catch ( ... )
        {
            std::throw_with_nested( std::runtime_error( "While validating the usage of config in the code" ) );
        }

        return nullptr;
    }();
}

void GlobalConfig::loadFromJson(
    const std::vector<Source>& filePaths, std::string prefix, const JsonLoadResults& results )
{
    validateUsage();

    if ( !prefix.empty() )
        prefix += '.';

    impl::Config::GlobalState& state = impl::Config::getGlobalState();
    state.finalized = true;

    if ( filePaths.empty() )
        return; // No files specified.

    try
    {
        // Load and parse the files.
        std::vector<Json::Value> jsonChain;
        jsonChain.reserve( filePaths.size() );
        for ( int index = 0; const Source& thisSource : filePaths )
        {
            index++;

            if ( const auto error = parseJsonFile( thisSource.path, jsonChain.emplace_back() ); !error.empty() )
                throw std::runtime_error( MLHELPERS_FMT( "File ({}): {}", index, error ) );
        };

        // Combine the files into a single JSON.
        Json::Value finalJson = jsonChain.front(); // Here `jsonChain` will never be empty.
        for ( std::size_t i = 1 /*sic*/; i < jsonChain.size(); i++ )
        {
            auto combineJson = [&state, &i, mayAddFields = filePaths[i].mayAddFields](
                                   auto& combineJson, Json::Value& curTarget, Json::Value& curOverride,
                                   const std::string& path /*has a trailing dot*/ ) -> void
            {
                auto targetMembersVec = curTarget.getMemberNames();
                std::set<std::string> targetMembers(
                    std::make_move_iterator( targetMembersVec.begin() ),
                    std::make_move_iterator( targetMembersVec.end() ) );

                for ( const auto& key : curOverride.getMemberNames() )
                {
                    std::string keyPath = path + key + ".";

                    if ( auto it = state.items.lower_bound( keyPath ); !mayAddFields && it != state.items.end() &&
                         it->first.starts_with( keyPath ) && !targetMembers.contains( key ) )
                        throw std::runtime_error( MLHELPERS_FMT(
                            "File ({}) attempts to override `{}`, which is missing from the previous files.", i + 1,
                            removeTrailingDot( keyPath ) ) );

                    auto& targetElem = curTarget[key];
                    auto& overrideElem = curOverride[key];

                    if ( targetElem.isObject() && overrideElem.isObject() )
                        combineJson( combineJson, targetElem, overrideElem, std::move( keyPath ) );
                    else
                        targetElem = overrideElem; // not moved: the check for unused fields reads the file after this
                }
            };

            combineJson( combineJson, finalJson, jsonChain[i], "" );
        }

        // Create a temporary map to hold the parsed items.
        // We need it to be able to roll back in case of an exception.
        impl::Config::ItemMap newItems;
        for ( const auto& [key, value] : state.items )
        {
            if ( key.starts_with( prefix ) )
                newItems.try_emplace(
                    std::string( key.begin() + prefix.size(), key.end() ), value->makeEmptyItemOfSameType() );
        }

        // Parse the items into the temporary map.
        for ( auto& [key, value] : newItems )
        {
            try
            {
                value->deserialize( impl::Config::findJsonField( finalJson, key ) );
            }
            catch ( const std::runtime_error& e )
            {
                Logs::error( "While processing field `{}`: {}", removeTrailingDot( key ), e.what() );
                std::throw_with_nested(
                    std::runtime_error(
                        MLHELPERS_FMT( "While processing field `{}`: {}", removeTrailingDot( key ), e.what() ) ) );
            }
            catch ( ... )
            {
                std::throw_with_nested(
                    std::runtime_error( MLHELPERS_FMT( "While processing field `{}`:", removeTrailingDot( key ) ) ) );
            }
        }

        { // Check for unused fields. One an earlier file has is that file's to answer for: it is spelled right, and may
          // be read by another application or by another build of this one.
            std::string unusedFields;

            for ( std::size_t i = 0; i < filePaths.size(); i++ )
            {
                if ( !filePaths[i].detectUnusedFields )
                    continue;

                bool foundUnusedFieldsInThisJson = false;

                auto lambda =
                    [&]( auto& lambda, const std::string& path /*has a trailing dot*/, const Json::Value& curJson )
                {
                    bool usedExactly = false;

                    if ( !path.empty() )
                    {
                        auto it = newItems.lower_bound( path );
                        usedExactly = it != newItems.end() && it->first == path;
                        bool usedChild = !usedExactly && it != newItems.end() && it->first.starts_with( path );

                        const bool inEarlierFile = std::any_of(
                            jsonChain.begin(), jsonChain.begin() + i,
                            [&path]( const Json::Value& earlier ) { return hasJsonField( earlier, path ); } );

                        if ( !usedExactly && !usedChild && !inEarlierFile )
                        {
                            if ( !unusedFields.empty() )
                                unusedFields += '\n';

                            if ( !foundUnusedFieldsInThisJson )
                            {
                                foundUnusedFieldsInThisJson = true;
                                unusedFields += MLHELPERS_FMT( "In file ({}):\n", i + 1 );
                            }

                            unusedFields += "- ";
                            unusedFields += removeTrailingDot( path );

                            return; // There's no point in checking the nested fields.
                        }
                    }

                    // Check nested fields.
                    if ( !usedExactly && curJson.isObject() )
                    {
                        for ( const std::string& memberName : curJson.getMemberNames() )
                            lambda( lambda, path + memberName + ".", curJson[memberName] );
                    }
                };

                lambda( lambda, {}, jsonChain[i] );
            }

            if ( !unusedFields.empty() )
            {
                const auto message = "Following config fields are unused:\n" + unusedFields;
                Logs::error( "{}", message ); // wasm catches nothing, so there it is the only word about the names
                throw std::runtime_error( message );
            }
        }

        // Insert the parsed fields into the global map (skipped in dry-run: validate only).
        if ( !results.dryRun )
        {
            for ( auto& [key, value] : newItems )
                state.items.at( std::string( prefix ) + key )->moveValueFrom( *value );
        }

        // Report the results.
        if ( results.combinedJson )
        {
            // Remove unused fields.
            if ( results.removeUnusedFieldsFromCombinedJson )
            {
                auto lambda = [&state]( auto& lambda, const std::string& path, Json::Value& curJson ) -> void
                {
                    if ( curJson.isObject() )
                    {
                        for ( const std::string& memberName : curJson.getMemberNames() )
                        {
                            std::string subPath = path + memberName + ".";

                            auto it = state.items.lower_bound( subPath );
                            if ( it == state.items.end() || !it->first.starts_with( subPath ) )
                            {
                                // MLHELPERS_LOG_FMT( info, "{} -> PRUNE", subPath );
                                curJson.removeMember( memberName );
                            }
                            else if ( it->first.size() > subPath.size() )
                            {
                                // MLHELPERS_LOG_FMT( info, "{} -> recurse", subPath );
                                lambda( lambda, subPath, curJson[memberName] );
                            }
                            else
                            {
                                // MLHELPERS_LOG_FMT( info, "{} -> used", subPath );
                            }
                        }
                    }
                };

                lambda( lambda, prefix, finalJson );
            }

            *results.combinedJson = finalJson;
        }
    }
    catch ( std::exception& e )
    {
        std::string message = "While processing the configuration file chain:\n";
        int index = 0;
        for ( const Source& source : filePaths )
            message += MLHELPERS_FMT( "  ({}) {}\n", ++index, PathUtils::pathToString( source.path ) );
        message += "Error:";
        message += e.what();
        std::throw_with_nested( std::runtime_error( message ) );
    }
}

} // namespace MLHelpers
