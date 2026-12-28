#include "AppConfig.h"

#include "global_config.h"

#include "Utils/FatalErrors.h"
#include "Utils/GeneralMacros.h"
#include "Utils/JsonUtils.h"
#include "Utils/Logs.h"
#include "Utils/PlatformDepended.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRStringConvert.h"
#include "MRMesh/MRSystem.h"
#include "MRMesh/MRSystemPath.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <json/reader.h>
#include <json/value.h>

#include <fstream>
#include <optional>

#ifndef IGNORE_UNUSED_CONFIG_FIELDS
#ifdef __EMSCRIPTEN__
#define IGNORE_UNUSED_CONFIG_FIELDS 1
#else
#define IGNORE_UNUSED_CONFIG_FIELDS 0
#endif
#endif

namespace
{

std::string appUIName = "SmileInspectorAppUI.json";
std::string themeName = "SmileInspectorTheme.json";
std::string itemsName = "SmileInspectorItems.json";
std::string layoutName = "SmileInspectorLayout.json";
std::string stylesName = "SmileInspectorStyles.json";
std::vector<std::string> configNames = { "GeneralConfig.json" };

std::pair<std::shared_ptr<MR::UniqueTemporaryFolder>, std::vector<std::filesystem::path>> webConfigPaths;
std::pair<std::unique_ptr<MR::UniqueTemporaryFolder>, std::vector<std::filesystem::path>> cmdConfigPaths;
std::pair<std::shared_ptr<MR::UniqueTemporaryFolder>, std::filesystem::path> webThemePath;

} // namespace

namespace AppConfig
{

namespace Files
{

std::string appUI()
{
    return appUIName;
}

std::string theme()
{
    return themeName;
}

const std::filesystem::path& webTheme()
{
    return webThemePath.second;
}

std::string items()
{
    return itemsName;
}

std::string layout()
{
    return layoutName;
}

std::string styles()
{
    return stylesName;
}

const std::vector<std::string>& config()
{
    return configNames;
}

const std::vector<std::filesystem::path>& webConfig()
{
    return webConfigPaths.second;
}

const std::vector<std::filesystem::path>& cmdConfig()
{
    return cmdConfigPaths.second;
}

void setAppUI( const std::string& name )
{
    appUIName = name;
}

void setItems( const std::string& name )
{
    itemsName = name;
}

void setLayout( const std::string& name )
{
    layoutName = name;
}

void setConfig( std::vector<std::string>&& files )
{
    configNames = std::move( files );
}

void setWebConfig( std::vector<std::filesystem::path>&& files, std::shared_ptr<MR::UniqueTemporaryFolder> folder )
{
    if ( files.empty() || !( folder && *folder ) )
    {
        Logs::error(
            "Set web config: files paths should exist with folder for them, files number: {}, folder: {}", files.size(),
            !folder ? "empty" : MR::utf8string( *folder ) );
    }
    webConfigPaths = { std::move( folder ), std::move( files ) };
}

void setWebTheme( std::filesystem::path&& file, std::shared_ptr<MR::UniqueTemporaryFolder> folder )
{
    if ( file.empty() || !( folder && *folder ) )
    {
        Logs::error(
            "Set web theme: files paths should exist with folder for them, file: {}, folder: {}",
            MR::utf8string( file ), !folder ? "empty" : MR::utf8string( *folder ) );
    }
    webThemePath = { std::move( folder ), std::move( file ) };
}

void setConfigFromCommandLine( int argc, char** argv )
{
    setConfigFromCommandLine( argc, argv, Json::Value() );
}

void setConfigFromCommandLine( int argc, char** argv, const Json::Value& base )
{
    Json::Value jsonConfig = base;

    std::vector<std::filesystem::path> paths;

    static std::string configPrefix = "-config.";
    // Without failIfExtra a value with a numeric prefix ("4sirabf6...", a Cognito client id) parses as a number.
    static const std::unique_ptr<Json::CharReader> valueReader = []
    {
        Json::CharReaderBuilder builder;
        builder["failIfExtra"] = true;
        return std::unique_ptr<Json::CharReader>( builder.newCharReader() );
    }();
    bool nextV{ false };
    std::string key;
    for ( int i = 1; i < argc; ++i )
    {
        std::string flag( argv[i] );
        if ( nextV )
        {
            if ( key == "file" )
            {
                paths.push_back( flag );
            }
            else
            {
                Json::Value val;
                auto& jsonKey = JsonUtils::getOrAddJsonSubtree( jsonConfig, key );
                if ( valueReader->parse( flag.data(), flag.data() + flag.size(), &val, nullptr ) )
                {
                    jsonKey = val;
                }
                else
                {
                    jsonKey = flag;
                }
            }
            nextV = false;
        }
        if ( flag.starts_with( configPrefix ) )
        {
            key = flag.substr( configPrefix.length() );
            nextV = true;
        }
    }

    std::unique_ptr<MR::UniqueTemporaryFolder> tempFolder;
    if ( jsonConfig )
    {
        tempFolder = std::make_unique<MR::UniqueTemporaryFolder>( MR::FolderCallback{} );
        std::filesystem::path path = *tempFolder / u8"cmd_config.json";
        (void)MR::serializeJsonValue( jsonConfig, path );
        paths.push_back( path );
    }
    if ( !paths.empty() )
        cmdConfigPaths = { std::move( tempFolder ), std::move( paths ) };
}

} // namespace Files

namespace
{

// Builds the ordered chain of config sources (later files override earlier ones):
// base resources config, then the web layer, then command-line overrides.
// Files of the application may add fields to the ones before them, so what only one application reads lives in its own
// file. The web layer and the command line only override: they come from outside and are not the place of a default.
// If `webOverride` is set, it replaces the current web-config layer (used to preview/apply an edited config).
std::vector<MLHelpers::GlobalConfig::Source> buildSources(
    const bool detectUnusedFields, const std::optional<std::filesystem::path>& webOverride = {} )
{
    std::vector<MLHelpers::GlobalConfig::Source> sources;
    for ( const auto& configFile : Files::config() )
        sources.emplace_back( MR::SystemPath::getResourcesDirectory() / configFile, detectUnusedFields, true );
    if ( webOverride )
        sources.emplace_back( *webOverride, detectUnusedFields );
    else
        for ( const auto& configFilePath : Files::webConfig() )
            sources.emplace_back( configFilePath, detectUnusedFields );
    for ( const auto& configFilePath : Files::cmdConfig() )
        sources.emplace_back( configFilePath, detectUnusedFields );
    return sources;
}

std::filesystem::path writeTempConfig( const MR::UniqueTemporaryFolder& folder, const std::string& configText )
{
    const std::filesystem::path filePath = folder / "AppConfigEdited.json";
    std::ofstream out( filePath, std::ios::binary );
    out << configText;
    return filePath;
}

} // namespace

void load( const bool ignoreUnusedFields )
{
    auto sources = buildSources( true );

    auto loadConfig = [&]
    {
#if MLHELPERS_IGNORE_UNUSED_CONFIG_FIELDS
        // Some plugins are not built on Emscripten, so without this we get a bunch of unused fields.
        for ( auto& source : sources )
            source.detectUnusedFields = false;
#endif
        if ( ignoreUnusedFields )
        {
            for ( auto& source : sources )
                source.detectUnusedFields = false;
        }

        Json::Value combinedJson;
        MLHelpers::GlobalConfig::JsonLoadResults results;
        results.combinedJson = &combinedJson;
        for ( auto& source : sources )
        {
            const auto& sourceFile = source.path;
            const char* existenceStatus = std::filesystem::exists( sourceFile ) ? " exists" : " not exists";
            Logs::info( "Config file {} {}", PathUtils::pathToString( sourceFile ), existenceStatus );
        }
        MLHelpers::GlobalConfig::loadFromJson( sources, {}, results );
    };

    try
    {
        loadConfig();
    }
    catch ( std::exception& e )
    {
        std::string msg = fmt::format( "Configuration error: {}", MR::systemToUtf8( e.what() ) );
        MLHelpers::fatalError( msg );
    }
}

std::string currentJson()
{
    try
    {
        // Ignore unused fields so the whole effective config is captured without spurious errors.
        auto sources = buildSources( false );
        Json::Value combinedJson;
        MLHelpers::GlobalConfig::JsonLoadResults results;
        results.combinedJson = &combinedJson;
        results.dryRun = true;
        MLHelpers::GlobalConfig::loadFromJson( sources, {}, results );
        return combinedJson.toStyledString();
    }
    catch ( std::exception& e )
    {
        Logs::error( "Failed to read the current config: {}", MR::systemToUtf8( e.what() ) );
        return {};
    }
}

std::string validateJson( const std::string& configText )
{
    try
    {
        MR::UniqueTemporaryFolder folder;
        const auto filePath = writeTempConfig( folder, configText );
        auto sources = buildSources( false, filePath );
        MLHelpers::GlobalConfig::JsonLoadResults results;
        results.dryRun = true;
        MLHelpers::GlobalConfig::loadFromJson( sources, {}, results );
        return {};
    }
    catch ( std::exception& e )
    {
        return MR::systemToUtf8( e.what() );
    }
}

std::string applyJson( const std::string& configText )
{
    // Validate first so a broken config never becomes the live web layer.
    if ( auto error = validateJson( configText ); !error.empty() )
        return error;

    try
    {
        auto folder = std::make_shared<MR::UniqueTemporaryFolder>();
        const auto filePath = writeTempConfig( *folder, configText );
        Files::setWebConfig( { filePath }, folder );
        auto sources = buildSources( false );
        MLHelpers::GlobalConfig::loadFromJson( sources, {}, {} );
        Logs::info( "Config editor applied a config edit live." );
        return {};
    }
    catch ( std::exception& e )
    {
        return MR::systemToUtf8( e.what() );
    }
}

} // namespace AppConfig
