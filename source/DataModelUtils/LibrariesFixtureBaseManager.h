#pragma once
#include "exports.h"

#include "LibrariesManager.h"

#include "DataModel/FixtureBase.h"

#include "MRMesh/MRExpected.h"

#include <filesystem>
#include <string>
#include <vector>

namespace Libraries
{

// The fixture base archives an account keeps on the configuration service: a mesh and a json of settings
// each. Only fetched and listed here; the archive is read when one is picked, by loadFixtureBaseArchive
class LibrariesFixtureBase : public LibrariesManager
{
public:
    DATAMODELUTILS_API static LibrariesFixtureBase& instance();

    // What the configuration names for the case type, or for every type, when it is listed; otherwise
    // the first one listed, so a case type that has any always has a default
    DATAMODELUTILS_API std::string defaultLibraryName( const Utils::CaseType caseType ) const override;
private:
    WebServices::CMSFileType fileType_() const override;
    std::string logName_() const override { return "Fixture base"; }
    std::filesystem::path cacheFolder_() const override;
    bool loadFromServer_() const override;
    const std::optional<std::vector<Utils::CaseType>>& loadFromServerOnlyForCaseTypes_() const override;
    bool loadFromConfigurationService_() const override;
    // none is built in: what the service sends is all there is
    const AvailableLibraries* availableLibraries_() const override { return nullptr; }
    const std::vector<std::string>& lookUpFolders_() const override;

    LibrariesFixtureBase() = default;
};

// A fixture base read whole: settings with every operation mesh loaded. What its json left out and was
// taken by default, or skipped as malformed, is told in warnings, in the user's language
struct LoadedFixtureBase
{
    DataModel::FixtureBase::Settings settings;
    std::vector<std::string> warnings;
};

// An archive with a settings json at its root and the meshes the json names beside it - what the service
// keeps and what a user picks from disk alike
DATAMODELUTILS_API MR::Expected<LoadedFixtureBase> loadFixtureBaseArchive(
    const std::filesystem::path& zipPath, const DataModel::FixtureBase::AppConfigParams& params );

// A settings json alone, its operations naming meshes by their own paths
DATAMODELUTILS_API MR::Expected<LoadedFixtureBase> loadFixtureBaseJson(
    const std::filesystem::path& jsonPath, const DataModel::FixtureBase::AppConfigParams& params );

// Either of the two above, by extension of the file
DATAMODELUTILS_API MR::Expected<LoadedFixtureBase> loadFixtureBaseFile(
    const std::filesystem::path& path, const DataModel::FixtureBase::AppConfigParams& params );

} // namespace Libraries
