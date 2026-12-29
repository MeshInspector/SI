#pragma once
#include "exports.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace Json
{
class Value;
}

namespace MR
{
class UniqueTemporaryFolder;
}

// The configuration the application runs on: which files it is assembled from, and the loading of
// them into the global config. Next to AppTheme, which does the same for the look - both are what an
// account replaces, and both are read at startup before anything is drawn.
namespace AppConfig
{

// Which files the application is configured by: the names it reads from its resources, and the paths
// of the ones that arrived from elsewhere - the Config Service, or the command line. A file an account
// sent lives in a temporary folder, so the folder is held alongside its paths and outlives them.
namespace Files
{

SETTINGS_API std::string appUI();
SETTINGS_API std::string theme();
SETTINGS_API std::string items();
SETTINGS_API std::string layout();
SETTINGS_API std::string styles();
SETTINGS_API const std::vector<std::string>& config();
SETTINGS_API const std::vector<std::filesystem::path>& webConfig();
SETTINGS_API const std::vector<std::filesystem::path>& cmdConfig();
SETTINGS_API const std::filesystem::path& webTheme();

SETTINGS_API void setAppUI( const std::string& name );
SETTINGS_API void setItems( const std::string& name );
SETTINGS_API void setLayout( const std::string& name );
SETTINGS_API void setConfig( std::vector<std::string>&& files );
SETTINGS_API void setWebConfig(
    std::vector<std::filesystem::path>&& files, std::shared_ptr<MR::UniqueTemporaryFolder> folder );
SETTINGS_API void setWebTheme( std::filesystem::path&& file, std::shared_ptr<MR::UniqueTemporaryFolder> folder );

// Reads the "-config.<key> <value>" arguments into a json of their own, kept beside the other configs.
SETTINGS_API void setConfigFromCommandLine( int argc, char** argv );
// Same as above, but starts from `base`. Command-line values override `base`.
SETTINGS_API void setConfigFromCommandLine( int argc, char** argv, const Json::Value& base );

} // namespace Files

// A field no code of the binary reads is an error, unless `ignoreUnusedFields` is set. `checkOwnFiles` keeps it one in
// the files of the application itself, those after the first: GeneralConfig.json is common and has fields of the
// others, while a field of an own file that neither the code nor the files before it know is a misspelled one.
SETTINGS_API void load( const bool ignoreUnusedFields = false, const bool checkOwnFiles = false );

// Returns the current effective config (base + web + command-line layers merged) as a pretty-printed JSON string.
SETTINGS_API std::string currentJson();

// Validates configText as a replacement web-config layer without applying it.
// Returns an empty string on success, or a human-readable error message on failure.
SETTINGS_API std::string validateJson( const std::string& configText );

// Applies configText live as the web-config layer (same path as the config service): parse, validate and commit.
// Returns an empty string on success, or a human-readable error message on failure (nothing is changed then).
SETTINGS_API std::string applyJson( const std::string& configText );

} // namespace AppConfig
