#pragma once
#include "exports.h"

#include "MainThread.h"

#include "Utils/CaseType.h"

#include <json/value.h>

#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

namespace WebServices
{
enum class CMSFileType;
}

namespace Libraries
{

// Which libraries a case type may use, as the configuration lists them
using AvailableLibraries = std::map<Utils::CaseType, std::vector<std::string>>;

// Where a fetched manifest is read and a fetched library listed, for every kind: set once at start, before anything
// is fetched. Left unset, both happen on the worker that fetched the file
DATAMODELUTILS_API void setMainThread( const Threading::MainThread& mainThread );
DATAMODELUTILS_API const Threading::MainThread& mainThread();

// One library the application can offer: built in, fetched from the service, found in a look-up folder
// or picked from disk by hand
struct LibraryFileInfo
{
    std::string name;
    std::filesystem::path path;
    int version = 0;
};

// The case types a manifest record is meant for. Naming none of them - no key, an empty string or
// an empty list - means every type there is, not no type at all
DATAMODELUTILS_API std::vector<Utils::CaseType> caseTypesForFile( const Json::Value& descriptionJson );

// The copy shipped with the application, taken when the service offers none of that name
DATAMODELUTILS_API std::filesystem::path getBuiltInLibraryPath( const std::string& libraryName );

// Whether a library serving these case types is worth fetching for the ones allowed now
DATAMODELUTILS_API bool needDownload(
    const std::vector<Utils::CaseType>& casesTypes,
    const std::optional<std::unordered_set<Utils::CaseType>>& allowedCasesTypes );

// The name a downloaded library is cached under. The checksum changes with the content, so a library
// replaced without raising its version is fetched all the same; a manifest carrying none leaves the
// version as the only thing to go by
DATAMODELUTILS_API std::string composeCachedFileName(
    const std::string& name, const std::string& checksum, const int version );

// Drops the copies this library had under earlier manifests, which nothing names any more
DATAMODELUTILS_API void removeOtherCachedCopies(
    const std::filesystem::path& folder, const std::string& name, const std::filesystem::path& keep );

// One kind of file the service may keep for an account - teeth libraries, attachment libraries, fixture
// bases: fetching the ones the manifest names, caching them by checksum, and listing what a case type may
// take. A kind says only what is its own: the type of its records, its cache folder, its configuration
class LibrariesManager
{
public:
    using LibraryFileInfo = Libraries::LibraryFileInfo;

    virtual ~LibrariesManager() = default;

    // Whether the configuration lets this kind be fetched from the service at all
    DATAMODELUTILS_API bool loadsFromServer() const;

    // Fetches in the background the files of this kind the manifest names, for the case types allowed
    DATAMODELUTILS_API void initDataFromServer( const Json::Value& manifestJson );

    // Highest priority first: picked by hand this session, *.zip of LibrariesLookUpFolders, fetched,
    // built-in. A file replaces the ones of its name a lower source has. A kind that lists built-in
    // libraries gets nothing fetched or built-in for a case type it does not list. The case type is the
    // caller's to pass: a manager does not pick what is active
    DATAMODELUTILS_API std::vector<LibraryFileInfo> getAvailableLibrariesForCaseType(
        const Utils::CaseType caseType ) const;

    // File picked from disk: listed for every case type till the end of session, over all other sources;
    // replaces one of its name picked before
    DATAMODELUTILS_API LibraryFileInfo addFromDisk( const std::filesystem::path& path );

    // The library a case type opens with; empty for a kind that has none
    DATAMODELUTILS_API virtual std::string defaultLibraryName( const Utils::CaseType caseType ) const;

    // The name of the background task that fetches the file, for asking whether it is still running
    DATAMODELUTILS_API static std::string downloadTaskName( const std::string& name );
    // Files of @p caseType fetched now and not listed yet: queued, downloading, or stored and not yet on main thread
    DATAMODELUTILS_API std::vector<std::string> downloading( const Utils::CaseType caseType ) const;
protected:
    LibrariesManager() = default;
    LibrariesManager( const LibrariesManager& ) = delete;
    LibrariesManager& operator=( const LibrariesManager& ) = delete;

    // What this kind is, for the manifest and for the log
    virtual WebServices::CMSFileType fileType_() const = 0;
    virtual std::string logName_() const = 0;
    virtual std::filesystem::path cacheFolder_() const = 0;

    // Its configuration, read by the literal keys of the kind
    virtual bool loadFromServer_() const = 0;
    virtual const std::optional<std::vector<Utils::CaseType>>& loadFromServerOnlyForCaseTypes_() const = 0;
    virtual bool loadFromConfigurationService_() const = 0;
    // Built-in files per case type; null when the kind ships none
    virtual const AvailableLibraries* availableLibraries_() const = 0;
    // Folders whose *.zip are listed over fetched and built-in files
    virtual const std::vector<std::string>& lookUpFolders_() const = 0;

    // A new manifest is about to be read
    virtual void onManifestRead_() {}
    // A fetched file is in the cache and listed, on the main thread
    virtual void onFileStored_(
        const std::string& /*name*/, const std::vector<Utils::CaseType>& /*caseTypes*/,
        const std::optional<std::unordered_set<Utils::CaseType>>& /*allowedCaseTypes*/ )
    {}

    std::map<Utils::CaseType, std::vector<LibraryFileInfo>> filesOnServer_;
private:
    std::optional<std::unordered_set<Utils::CaseType>> allowedCaseTypes_() const;
    // read anew each time, so a file put into a folder shows without restart
    std::vector<LibraryFileInfo> lookUpFiles_() const;

    std::vector<LibraryFileInfo> addedByHand_;

    // Stored file is listed, or its fetch ended with nothing to list
    void settleDownload_( const std::string& name );
    mutable std::mutex downloadingMutex_;
    // By name: case types of every file queued. Whether one is on its way is told by state of its task in TaskManager,
    // so canceled or restarted task counts as it is
    std::map<std::string, std::vector<Utils::CaseType>> fetched_;
    // queued and not listed yet: covers task Finished before its stored file is listed on main thread
    std::set<std::string> unlisted_;
};

} // namespace Libraries
