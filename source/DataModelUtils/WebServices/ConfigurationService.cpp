#include "ConfigurationService.h"

#include "../LibrariesManager.h"
#include "CMSCommunication.h"
#include "Request.h"
#include "RequestedFilesOrder.h"
#include "RequestSending.h"
#include "WebAuthorization.h"
#include "WebSettings.h"

#include "Settings/AppConfig.h"
#include "Utils/MultithreadUtils.h"
#include "Utils/SensitiveLogger.h"
#include "Utils/sha256utils.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <random>

namespace
{

constexpr char GENERAL_CONFIG_WEB_DELTA[] = "AppConfigDiff.json";
constexpr char WEB_THEME[] = "UserTheme.json";
constexpr char WEB_ICONS_DELTA[] = "IconsDiff.zip";
constexpr char WEB_STYLES[] = "UserStyles.json";
constexpr char WEB_SQUARE_LOGO[] = "SquareLogo.svg";
constexpr char WEB_WIDE_LOGO[] = "WideLogo.svg";

// Result of local download
struct ConfigFileDownloadResult
{
    std::string url; // presigned S3 url used for download
    std::string fileName; // file name derived from url
    std::filesystem::path path; // saved local path
    MLHELPERS_REFLECTED((url)(fileName)(path))
};

// Base API url, e.g. https://api.dev.meshlib.io
std::string sBaseConfigServiceUrl()
{
    return WebServices::getEnvironment().webConfigurationServiceUrl;
}

// The request for what the service says about the file an application of this version takes
WebServices::Request sEffectiveConfigurationRequest(
    const std::string& appName, const std::string& configName, const std::string& maxVersion, const std::string& token )
{
    WebServices::Request req( sBaseConfigServiceUrl() + "v1/configurations/effective/" + appName + "/" + configName );
    req.setHeaders( { { "Authorization", "Bearer " + token } } );
    req.setParameters( { { "maxVersion", maxVersion } } );
    req.setMethod( WebServices::Request::Method::Get );
    return req;
}

// What the service says about one file, by its status and what it sent, for one file and for an item of the bulk alike.
// Nothing rather than an error when the service has no such file: it answers 404 both for a name it does not know and
// for one this account has not set, and neither is a failure of ours
WebServices::ConfigService::ConfigurationAnswer sConfigurationAnswer(
    const int status, const MR::Expected<Json::Value>& info )
{
    if ( status == 404 )
        return std::optional<WebServices::ConfigService::ConfigurationInfo>{};
    if ( !info )
        return MR::unexpected( info.error() );

    WebServices::ConfigService::ConfigurationInfo result;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>( result, *info );
    return result;
}

MR::Expected<std::optional<WebServices::ConfigService::ConfigurationInfo>> sParseConfiguration(
    const WebServices::Response& resp )
{
    Logs::Sensitive::trace( "{}", resp.toString() );
    // the code is taken from the response itself: parseResponse turns it into a sentence and loses it
    return sConfigurationAnswer( resp.code, WebServices::parseResponse( resp ) );
}

MR::Expected<std::optional<WebServices::ConfigService::ConfigurationInfo>> sGetEffectiveConfiguration(
    const std::string& appName, const std::string& configName, const std::string& maxVersion, const std::string& token )
{
    // a worker waits for it, nobody draws it: the frame of its answer is no activity of the user
    return sParseConfiguration(
        WebServices::sendRequestAndWait(
            sEffectiveConfigurationRequest( appName, configName, maxVersion, token ), { .wakeViewer = false } ) );
}

void sGetEffectiveConfigurationAsync(
    const std::string& appName, const std::string& configName, const std::string& maxVersion, const std::string& token,
    std::function<void( const MR::Expected<std::optional<WebServices::ConfigService::ConfigurationInfo>>& config )>
        onDone )
{
    // nobody waits for it in front of the screen: the frame of its answer is no activity of the user
    WebServices::sendRequestAsync(
        sEffectiveConfigurationRequest( appName, configName, maxVersion, token ), {},
        [onDone = std::move( onDone )]( const WebServices::Response& resp )
        { onDone( sParseConfiguration( resp ) ); } );
}

// One request about all @p configNames: each an item of its own, as sEffectiveConfigurationRequest asks about one
WebServices::Request sBulkConfigurationsRequest(
    const std::string& appName, const std::vector<std::string>& configNames, const std::string& maxVersion,
    const std::string& token )
{
    Json::Value body;
    auto& items = body["items"];
    items = Json::arrayValue;
    for ( const auto& configName : configNames )
    {
        Json::Value item;
        item["type"] = "EFFECTIVE";
        item["appName"] = appName;
        item["configName"] = configName;
        item["maxVersion"] = maxVersion;
        items.append( std::move( item ) );
    }
    WebServices::Request req( sBaseConfigServiceUrl() + "v1/configurations/bulk" );
    req.setMethod( WebServices::Request::Method::Post );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + token } } );
    req.setBody( body.toStyledString() );
    return req;
}

// The answer about one file of a bulk request, by the name it repeats from its request: orderByRequestedFilePaths
// puts it in its place among the asked
struct BulkConfigurationEntry
{
    std::string filePath; // the configName of the request
    WebServices::ConfigService::ConfigurationAnswer answer;
};

// One item of the bulk answer, by its own status, read as the answer about one file
WebServices::ConfigService::ConfigurationAnswer sBulkItemAnswer( const Json::Value& item )
{
    const auto status = item["status"].asInt();
    if ( status / 100 == 2 && item["effective"].isObject() )
        return sConfigurationAnswer( status, item["effective"] );
    return sConfigurationAnswer(
        status,
        MR::unexpected( item["error"].isString() ? item["error"].asString() : fmt::format( "status {}", status ) ) );
}

// The answers in the order of @p configNames, matched by name. A service with no bulk request at all - an older one,
// or another environment, answers 404 or 405 to the whole - is an error as any other failure of the request: whoever
// asked asks about each file by itself
MR::Expected<std::vector<WebServices::ConfigService::ConfigurationAnswer>> sParseBulkConfigurations(
    const WebServices::Response& resp, const std::vector<std::string>& configNames )
{
    Logs::Sensitive::trace( "{}", resp.toString() );

    // read before parseResponse, which turns the code into a sentence and loses it
    if ( const auto code = resp.code; code == 404 || code == 405 )
        return MR::unexpected( std::string( "The configuration service has no bulk request" ) );

    const auto parsed = WebServices::parseResponse( resp );
    if ( !parsed )
        return MR::unexpected( parsed.error() );

    std::vector<BulkConfigurationEntry> entries;
    for ( const auto& item : ( *parsed )["items"] )
        entries.push_back(
            { .filePath = item["request"]["configName"].asString(), .answer = sBulkItemAnswer( item ) } );

    // its words are of a file and its url; here the item of a file is missing, or names it otherwise
    const auto ordered = WebServices::orderByRequestedFilePaths( entries, configNames );
    if ( !ordered )
        return MR::unexpected(
            fmt::format( "The bulk answer does not match the files asked about: {}", ordered.error() ) );
    std::vector<WebServices::ConfigService::ConfigurationAnswer> answers;
    answers.reserve( ordered->size() );
    for ( const auto& entry : *ordered )
        answers.push_back( entry.answer );
    return answers;
}

MR::Expected<void> sCheckConfigurationsCount( const std::vector<std::string>& configNames )
{
    if ( configNames.size() > WebServices::ConfigService::cMaxConfigurationsAtOnce )
        return MR::unexpected(
            fmt::format(
                "{} configuration files asked for at once, the service takes at most {}", configNames.size(),
                WebServices::ConfigService::cMaxConfigurationsAtOnce ) );
    return {};
}

MR::Expected<void> sCheckBeforeDownload( const std::filesystem::path& path, const MR::ProgressCallback& progressCb )
{
    if ( path.empty() )
        return MR::unexpected( "Target path is empty" );
    if ( !MR::reportProgress( progressCb, 0.f ) )
        return MR::unexpected( MR::stringOperationCanceled() );
    return {};
}

MR::Expected<void> sDownloadConfigurationToFolder(
    const std::string& presignedUrl, const std::filesystem::path& path, MR::ProgressCallback progressCb,
    const std::optional<int> timeoutMs )
{
    if ( const auto checked = sCheckBeforeDownload( path, progressCb ); !checked )
        return checked;

    const auto res = WebServices::downloadFile( presignedUrl, path, {}, progressCb, timeoutMs );
    if ( !res )
        return MR::unexpected( res.error() );

    return {};
}

// Copy of the file under its checksum, or nothing when there is nothing to name it by
std::filesystem::path sCachedPath(
    const std::filesystem::path& cacheFolder, const std::string& configName,
    const WebServices::ConfigService::ConfigurationInfo& config )
{
    if ( cacheFolder.empty() || !config.checksum || config.checksum->empty() )
        return {};
    return cacheFolder / Libraries::composeCachedFileName( configName, *config.checksum, 0 );
}

void sStoreInCache(
    const std::filesystem::path& path, const std::filesystem::path& cached, const std::filesystem::path& cacheFolder,
    const std::string& configName, const std::string& checksum )
{
    // used for this run all the same: only copy that matches is kept
    if ( !checksumMatches( path, checksum ) )
    {
        Logs::warn( "Configuration '{}' does not match its checksum, not cached", configName );
        return;
    }
    std::error_code ec;
    // in wasm the folder made at start is hidden by the IndexedDB mounted over its parent
    std::filesystem::create_directories( cacheFolder, ec );
    // written aside and renamed: IndexedDB, persisted after every write, never holds a copy cut short under its
    // name. The name is of this writer alone - two instances share the folder on the desktop - and one
    // removeOtherCachedCopies clears, should the rename never happen. Another instance may clear it while it is
    // being written: the rename fails then, and the file is only not cached
    const auto writing = cacheFolder /
        Libraries::composeCachedFileName( configName, fmt::format( "writing{:08x}", std::random_device{}() ), 0 );
    std::filesystem::copy_file( path, writing, std::filesystem::copy_options::overwrite_existing, ec );
    if ( !ec )
        std::filesystem::rename( writing, cached, ec );
    if ( ec )
    {
        Logs::warn( "Configuration '{}' not cached: {}", configName, ec.message() );
        std::filesystem::remove( writing, ec );
        return;
    }
    Libraries::removeOtherCachedCopies( cacheFolder, configName, cached );
}

// What the answer of the service leaves to do: nothing, when there is no file or its copy is taken from the cache,
// or the download from the url, kept in the cache after under its checksum
struct ConfigurationSource
{
    std::optional<WebServices::ConfigService::DownloadOutcome> outcome; // set: nothing to download
    std::string url;
    std::string version;
    std::filesystem::path cached; // empty: not to be cached
    std::string checksum;
};

ConfigurationSource sResolveSource(
    const std::optional<WebServices::ConfigService::ConfigurationInfo>& meta, const std::string& appName,
    const std::string& configName, const std::filesystem::path& path, const std::filesystem::path& cacheFolder )
{
    using WebServices::ConfigService::DownloadOutcome;
    if ( !meta )
    {
        Logs::info( "Configuration '{}' for app '{}' is not provided by the server", configName, appName );
        // account dropped the file: copy kept from before must not come back
        if ( !cacheFolder.empty() )
            Libraries::removeOtherCachedCopies( cacheFolder, configName, {} );
        return { .outcome = DownloadOutcome::NotProvided };
    }

    const WebServices::ConfigService::ConfigurationInfo& config = *meta;
    Logs::info(
        "Response about configuration '{}' (version {}, checksum {}) for app '{}' successfully got from server",
        config.configName, config.version, config.checksum.value_or( "not provided" ), config.appName );

    // checked again, not trusted by its name: another tab writing the same IndexedDB may have torn it
    const auto cached = sCachedPath( cacheFolder, configName, config );
    std::error_code ec;
    const bool inCache = !cached.empty() && std::filesystem::exists( cached, ec );
    // verdict is kept: copy that could not be removed is still not taken
    const bool whole = inCache && checksumMatches( cached, *config.checksum );
    if ( inCache && !whole )
    {
        Logs::warn( "Configuration '{}' in cache does not match its checksum, downloaded again", configName );
        std::filesystem::remove( cached, ec );
    }
    if ( whole )
    {
        std::filesystem::copy_file( cached, path, std::filesystem::copy_options::overwrite_existing, ec );
        if ( !ec )
        {
            Logs::info( "Configuration '{}' taken from cache", configName );
            return { .outcome = DownloadOutcome::TakenFromCache };
        }
        Logs::warn( "Configuration '{}' not taken from cache: {}", configName, ec.message() );
    }
    return {
        .url = config.downloadUrl.value_or( "" ),
        .version = config.version,
        .cached = cached,
        .checksum = config.checksum.value_or( "" ) };
}

MR::Expected<std::string> sDownloadUrl(
    const ConfigurationSource& source, const std::string& appName, const std::string& configName )
{
    if ( source.url.empty() )
        return MR::unexpected( "downloadUrl is not provided by the server" );
    Logs::info(
        "Url of configuration '{}' (version {}) for app '{}' successfully got from Response", configName,
        source.version, appName );
    return source.url;
}

void sKeepDownloaded(
    const ConfigurationSource& source, const std::filesystem::path& path, const std::filesystem::path& cacheFolder,
    const std::string& configName )
{
    if ( !source.cached.empty() )
        sStoreInCache( path, source.cached, cacheFolder, configName, source.checksum );
}

} // namespace

namespace WebServices
{

bool isWebConfigurationServiceEnabled()
{
    return WebServices::getEnvironment().webConfigurationServiceEnabled;
}

namespace ConfigService
{

std::string getConfigFileName()
{
    return GENERAL_CONFIG_WEB_DELTA;
}

std::string getThemeFileName()
{
    return WEB_THEME;
}

std::string getIconsFileName()
{
    return WEB_ICONS_DELTA;
}

std::string getStylesFileName()
{
    return WEB_STYLES;
}

std::string getSquareLogoFileName()
{
    return WEB_SQUARE_LOGO;
}

std::string getWideLogoFileName()
{
    return WEB_WIDE_LOGO;
}

std::string getManifestFileName()
{
    return MANIFEST_FILE_NAME;
}

MR::Expected<std::vector<ConfigurationAnswer>> getConfigurations(
    const std::string& appName, const std::vector<std::string>& configNames, const std::string& maxVersion,
    const std::string& token )
{
    if ( const auto counted = sCheckConfigurationsCount( configNames ); !counted )
        return MR::unexpected( counted.error() );
    if ( configNames.empty() )
        return std::vector<ConfigurationAnswer>{};

    // a worker waits for it, nobody draws it: the frame of its answer is no activity of the user
    return sParseBulkConfigurations(
        WebServices::sendRequestAndWait(
            sBulkConfigurationsRequest( appName, configNames, maxVersion, token ), { .wakeViewer = false } ),
        configNames );
}

void getConfigurationsAsync(
    const std::string& appName, const std::vector<std::string>& configNames, const std::string& maxVersion,
    const std::string& token, OnConfigurationsGot onDone )
{
    if ( const auto counted = sCheckConfigurationsCount( configNames ); !counted )
        return onDone( MR::unexpected( counted.error() ) );
    if ( configNames.empty() )
        return onDone( std::vector<ConfigurationAnswer>{} );

    // nobody waits for it in front of the screen: the frame of its answer is no activity of the user
    WebServices::sendRequestAsync(
        sBulkConfigurationsRequest( appName, configNames, maxVersion, token ), {},
        [configNames, onDone = std::move( onDone )]( const WebServices::Response& resp )
        { onDone( sParseBulkConfigurations( resp, configNames ) ); } );
}

MR::Expected<DownloadOutcome> downloadConfigurationFile(
    const std::string& appName, const std::string& configName, const std::string& maxVersion,
    const std::filesystem::path& path, const std::string& token, const std::filesystem::path& cacheFolder,
    const std::optional<int> timeoutMs, MR::ProgressCallback progressCb )
{
    return downloadConfigurationFile(
        appName, configName, sGetEffectiveConfiguration( appName, configName, maxVersion, token ), path, cacheFolder,
        timeoutMs, std::move( progressCb ) );
}

void downloadConfigurationFileAsync(
    const std::string& appName, const std::string& configName, const std::string& maxVersion,
    const std::filesystem::path& path, const std::string& token, const std::filesystem::path& cacheFolder,
    const std::optional<int> timeoutMs, OnConfigurationDownloaded onDone, MR::ProgressCallback progressCb )
{
    sGetEffectiveConfigurationAsync(
        appName, configName, maxVersion, token,
        [appName, configName, path, cacheFolder, onDone = std::move( onDone ), progressCb = std::move( progressCb ),
         timeoutMs]( const ConfigurationAnswer& answer )
        {
            downloadConfigurationFileAsync(
                appName, configName, answer, path, cacheFolder, timeoutMs, onDone, progressCb );
        } );
}

std::optional<DownloadOutcome> takeConfigurationFileWithoutDownload(
    const std::string& appName, const std::string& configName, const ConfigurationAnswer& answer,
    const std::filesystem::path& path, const std::filesystem::path& cacheFolder )
{
    if ( !answer )
        return {};
    return sResolveSource( *answer, appName, configName, path, cacheFolder ).outcome;
}

MR::Expected<DownloadOutcome> downloadConfigurationFile(
    const std::string& appName, const std::string& configName, const ConfigurationAnswer& answer,
    const std::filesystem::path& path, const std::filesystem::path& cacheFolder, const std::optional<int> timeoutMs,
    MR::ProgressCallback progressCb )
{
    if ( !answer )
        return MR::unexpected( answer.error() );

    const auto source = sResolveSource( *answer, appName, configName, path, cacheFolder );
    if ( source.outcome )
        return *source.outcome;

    const auto url = sDownloadUrl( source, appName, configName );
    if ( !url )
        return MR::unexpected( url.error() );

    if ( const auto downloaded = sDownloadConfigurationToFolder( *url, path, progressCb, timeoutMs ); !downloaded )
        return MR::unexpected( downloaded.error() );
    sKeepDownloaded( source, path, cacheFolder, configName );
    return DownloadOutcome::Downloaded;
}

void downloadConfigurationFileAsync(
    const std::string& appName, const std::string& configName, const ConfigurationAnswer& answer,
    const std::filesystem::path& path, const std::filesystem::path& cacheFolder, const std::optional<int> timeoutMs,
    OnConfigurationDownloaded onDone, MR::ProgressCallback progressCb )
{
    if ( !answer )
        return onDone( MR::unexpected( answer.error() ) );

    const auto source = sResolveSource( *answer, appName, configName, path, cacheFolder );
    if ( source.outcome )
        return onDone( *source.outcome );

    const auto url = sDownloadUrl( source, appName, configName );
    if ( !url )
        return onDone( MR::unexpected( url.error() ) );
    if ( const auto checked = sCheckBeforeDownload( path, progressCb ); !checked )
        return onDone( MR::unexpected( checked.error() ) );

    WebServices::downloadFile(
        { .url = *url,
          .filePath = path,
          .async = true,
          .postCollback =
              [source, path, cacheFolder, configName, onDone]( const std::filesystem::path&, const std::string& error )
          {
              if ( !error.empty() )
                  return onDone( MR::unexpected( error ) );
              sKeepDownloaded( source, path, cacheFolder, configName );
              onDone( DownloadOutcome::Downloaded );
          },
          .progressCb = progressCb,
          .timeout = timeoutMs } );
}

} // namespace ConfigService

} // namespace WebServices
