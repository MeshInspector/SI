#pragma once
#include "exports.h"

#include "LibrariesManager.h"

#include "Utils/CaseType.h"

#include <json/value.h>

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace DataModel
{
class Attachment;
class AttachmentShape;
class AttachmentsLibrary;
} // namespace DataModel

namespace Libraries
{

class LibrariesAttachments : public LibrariesManager
{
public:
    // singleton instance
    DATAMODELUTILS_API static LibrariesAttachments& instance();

    // return default library name
    DATAMODELUTILS_API std::string defaultLibraryName( const Utils::CaseType caseType ) const override;

    DATAMODELUTILS_API static std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>> collectZipAttachmentLibraries(
        const std::filesystem::path& path );

    // add library and remove libraries with name equals to new library name
    DATAMODELUTILS_API static void addLibraryWithOverrideIfNameExists(
        std::shared_ptr<DataModel::AttachmentsLibrary> library,
        std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>>& libraries );

    // Shapes of every library file available for @p caseType, library of higher priority replacing one of same name;
    // empty, said in log, when none is read. What tool and automatic placement both take shapes from
    DATAMODELUTILS_API static std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>> loadShapeLibraries(
        const Utils::CaseType caseType );
private:
    WebServices::CMSFileType fileType_() const override;
    std::string logName_() const override { return "Attachments library"; }
    std::filesystem::path cacheFolder_() const override;
    bool loadFromServer_() const override;
    const std::optional<std::vector<Utils::CaseType>>& loadFromServerOnlyForCaseTypes_() const override;
    bool loadFromConfigurationService_() const override;
    const AvailableLibraries* availableLibraries_() const override;
    const std::vector<std::string>& lookUpFolders_() const override;

    LibrariesAttachments() = default;
    LibrariesAttachments( const LibrariesAttachments& ) = delete;
    LibrariesAttachments& operator=( const LibrariesAttachments& ) = delete;
    LibrariesAttachments( LibrariesAttachments&& ) noexcept = delete;
    LibrariesAttachments& operator=( LibrariesAttachments&& ) noexcept = delete;
};

} // namespace Libraries
