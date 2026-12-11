#pragma once
#include "../exports.h"

namespace MR
{
class UniqueTemporaryFolder;
}

namespace WebServices
{

DATAMODELUTILS_API bool isWebConfigurationServiceEnabled();

namespace ConfigService
{
DATAMODELUTILS_API std::string getConfigFileName();
DATAMODELUTILS_API std::string getThemeFileName();
DATAMODELUTILS_API std::string getIconsFileName();
DATAMODELUTILS_API std::string getStylesFileName();
// The two marks of an account: the smile alone, drawn in a square slot by the header, the sign-in
// screen and the panel of the viewer, and the wide one with its wording, which heads the case summary.
DATAMODELUTILS_API std::string getSquareLogoFileName();
DATAMODELUTILS_API std::string getWideLogoFileName();
DATAMODELUTILS_API std::string getManifestFileName();

// What came of asking for a file. The service answers 404 both for a name it does not know and for one
// this account has not set, so there is a third outcome besides the file and an error: nothing to take.
enum class DownloadOutcome
{
    Downloaded,
    TakenFromCache,
    NotProvided,
};

// What the service says about a file: its version, where to download it and its checksum
struct ConfigurationInfo
{
    std::string appName;
    std::string configName;
    std::string version;
    std::optional<std::string> downloadUrl; // nullable in spec
    std::optional<std::string> checksum; // nullable in spec
    MLHELPERS_REFLECTED((appName)(configName)(version)(downloadUrl)(checksum))
};
// The answer about one file: nothing when the service has no such file for this account, as its 404 tells
using ConfigurationAnswer = MR::Expected<std::optional<ConfigurationInfo>>;

// How many files the service takes in one request
constexpr size_t cMaxConfigurationsAtOnce = 50;
// What the service says about each of @p configNames, in their order, by one request for all: a file the service
// has not, or fails on, does not fail the others. A service with no such request is an error of the whole: whoever
// asked asks about each by itself (downloadConfigurationFile with maxVersion). At most cMaxConfigurationsAtOnce names
DATAMODELUTILS_API MR::Expected<std::vector<ConfigurationAnswer>> getConfigurations(
    const std::string& appName, const std::vector<std::string>& configNames, const std::string& maxVersion,
    const std::string& token );
// The same without waiting, for the single threaded build: @p onDone gets the answers on the main thread
using OnConfigurationsGot = std::function<void( const MR::Expected<std::vector<ConfigurationAnswer>>& answers )>;
DATAMODELUTILS_API void getConfigurationsAsync(
    const std::string& appName, const std::vector<std::string>& configNames, const std::string& maxVersion,
    const std::string& token, OnConfigurationsGot onDone );

// Saves the file to path. With cacheFolder given, keeps copy there named after its checksum and takes
// it instead of downloading while the service reports the same checksum
DATAMODELUTILS_API MR::Expected<DownloadOutcome> downloadConfigurationFile(
    const std::string& appName, const std::string& configName, const std::string& maxVersion,
    const std::filesystem::path& path, const std::string& token, const std::filesystem::path& cacheFolder = {},
    const std::optional<int> timeoutMs = {}, MR::ProgressCallback progressCb = {} );
// The same without waiting, for the single threaded build: the answer of the service and the file come by callbacks,
// and @p onDone gets the outcome on the main thread
using OnConfigurationDownloaded = std::function<void( const MR::Expected<DownloadOutcome>& outcome )>;
DATAMODELUTILS_API void downloadConfigurationFileAsync(
    const std::string& appName, const std::string& configName, const std::string& maxVersion,
    const std::filesystem::path& path, const std::string& token, const std::filesystem::path& cacheFolder,
    const std::optional<int> timeoutMs, OnConfigurationDownloaded onDone, MR::ProgressCallback progressCb = {} );

// What the answer of getConfigurations settles with no download at all: NotProvided - the copies cached before are
// dropped - or TakenFromCache, the copy of its checksum put at @p path. Nothing: a download is needed, or the answer is
// an error
DATAMODELUTILS_API std::optional<DownloadOutcome> takeConfigurationFileWithoutDownload(
    const std::string& appName, const std::string& configName, const ConfigurationAnswer& answer,
    const std::filesystem::path& path, const std::filesystem::path& cacheFolder );

// Both of the above for a file already asked about by getConfigurations: from the cache or by its url, with no request
// about it again
DATAMODELUTILS_API MR::Expected<DownloadOutcome> downloadConfigurationFile(
    const std::string& appName, const std::string& configName, const ConfigurationAnswer& answer,
    const std::filesystem::path& path, const std::filesystem::path& cacheFolder = {},
    const std::optional<int> timeoutMs = {}, MR::ProgressCallback progressCb = {} );
DATAMODELUTILS_API void downloadConfigurationFileAsync(
    const std::string& appName, const std::string& configName, const ConfigurationAnswer& answer,
    const std::filesystem::path& path, const std::filesystem::path& cacheFolder, const std::optional<int> timeoutMs,
    OnConfigurationDownloaded onDone, MR::ProgressCallback progressCb = {} );

} // namespace ConfigService

} // namespace WebServices
