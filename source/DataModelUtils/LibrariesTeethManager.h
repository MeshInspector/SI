#pragma once
#include "exports.h"

#include "LibrariesManager.h"

#include "Utils/CaseType.h"

#include "MRMesh/MRExpected.h"

#include <json/value.h>

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace DataModel
{
class Library;
}

namespace Libraries
{
// give a pointer to the library object
DATAMODELUTILS_API std::shared_ptr<DataModel::Library> getLibrary( const Utils::CaseType caseType );
DATAMODELUTILS_API MR::Expected<void> checkDefaultTeethLibraryAvailable( const Utils::CaseType caseType );
DATAMODELUTILS_API MR::Expected<void> checkTeethLibraryForCaseTypeAvailable( const Utils::CaseType caseType );

class LibrariesTeeth : public LibrariesManager
{
public:
    // singleton instance
    static DATAMODELUTILS_API LibrariesTeeth& instance();

    DATAMODELUTILS_API static std::shared_ptr<DataModel::Library> getLibraryFromPath(
        const std::filesystem::path& path );

    // load library from disk (path related to app resourses) and return it as shared_ptr
    DATAMODELUTILS_API static std::shared_ptr<DataModel::Library> getLibraryFromApplicationStorage(
        const std::string& name );

    // gets current library for the case type, the default one loaded when none is
    DATAMODELUTILS_API std::shared_ptr<DataModel::Library> getLibrary( const Utils::CaseType caseType );

    // gets library name which currently load
    // SP::TODO not working:(
    DATAMODELUTILS_API std::string getLibraryName( const Utils::CaseType caseType );

    // return library name for given case type
    DATAMODELUTILS_API std::string defaultLibraryName( const Utils::CaseType caseType ) const override;

    // loads default library and make it as current
    DATAMODELUTILS_API bool loadDefaultLibrary( const Utils::CaseType caseType );

    // load library and make it current
    DATAMODELUTILS_API bool loadLibrary(
        const std::filesystem::path& path, const std::optional<Utils::CaseType>& caseType = {} );

    // set library as current
    DATAMODELUTILS_API bool setLibrary(
        std::shared_ptr<DataModel::Library> library, const std::string& name,
        const std::optional<Utils::CaseType>& caseType = {} );

    // reset current library
    DATAMODELUTILS_API void resetLibrary();

    DATAMODELUTILS_API std::shared_ptr<DataModel::Library> getLibraryByNameForCaseType(
        const Utils::CaseType caseType, const std::string& name ) const;
private:
    WebServices::CMSFileType fileType_() const override;
    std::string logName_() const override { return "Teeth library"; }
    std::filesystem::path cacheFolder_() const override;
    bool loadFromServer_() const override;
    const std::optional<std::vector<Utils::CaseType>>& loadFromServerOnlyForCaseTypes_() const override;
    bool loadFromConfigurationService_() const override;
    const AvailableLibraries* availableLibraries_() const override;
    const std::vector<std::string>& lookUpFolders_() const override;
    // What was current may come from a manifest that changed
    void onManifestRead_() override { resetLibrary(); }
    // The library a case type opens with has arrived: the current one may be its fallback
    void onFileStored_(
        const std::string& name, const std::vector<Utils::CaseType>& caseTypes,
        const std::optional<std::unordered_set<Utils::CaseType>>& allowedCaseTypes ) override;

    LibrariesTeeth() = default;
    LibrariesTeeth( const LibrariesTeeth& ) = delete;
    LibrariesTeeth& operator=( const LibrariesTeeth& ) = delete;
    LibrariesTeeth( LibrariesTeeth&& ) noexcept = delete;
    LibrariesTeeth& operator=( LibrariesTeeth&& ) noexcept = delete;

    enum class LibraryDownloadStatus
    {
        None,
        Downloading,
        Success,
        Failed
    };

    struct LibraryInfo
    {
        std::shared_ptr<DataModel::Library> library;
        std::string name;
        std::optional<Utils::CaseType> caseType; // if not set => use for all case types
        LibraryDownloadStatus downloadStatus_ = LibraryDownloadStatus::None;
        operator bool() const { return library.operator bool(); }
    };

    // Precondition: mutexCurrentLibrary_ must be held by the caller
    LibraryInfo tryGetIfCurrentLibraryLoaded_( const Utils::CaseType caseType );
    // Precondition: mutexCurrentLibrary_ must be held by the caller
    bool loadDefaultLibraryLocked_( const Utils::CaseType caseType );

    LibraryInfo getCurrentLibraryInfo_( const Utils::CaseType caseType );

    std::shared_mutex mutexCurrentLibrary_;
    LibraryInfo currentLibrary_;
}; // LibrariesTeeth

} // namespace Libraries
