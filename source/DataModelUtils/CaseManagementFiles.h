#pragma once
#include "exports.h"

#include "WebServices/CMSCommunication.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The files of a case: its manifest, finding, downloading and saving them - into the case of the CMS or into its
// folder for a local one
namespace CaseManagement
{

using ManifestFilesDesc = std::map<std::string, WebServices::CMSFileDescription>;
using ManifestFileDesc = std::pair<std::string, WebServices::CMSFileDescription>;

struct SaveFileData
{
    // path to uploading file on disk (eq C:/{TEMP}/file.stl)
    std::filesystem::path path;

    // pathOnServer (eq export/time/file.stl) if empty use path.filename() - file.stl
    std::string pathOnServer;

    // if we want to save file to manifest set file description
    std::optional<WebServices::CMSFileDescription> manifestDesc;

    // if allowDeleteSourceFile is true we can delete source file
    bool allowDeleteSourceFile = true;
};

DATAMODELUTILS_API MR::Expected<std::filesystem::path> createManifestFile(
    const std::filesystem::path& folder,
    const std::vector<std::pair<std::string, WebServices::CMSFileDescription>>& files );
DATAMODELUTILS_API MR::Expected<Json::Value> getManifest( const bool forceUpdateFromServer = false );
DATAMODELUTILS_API MR::Expected<void> updateManifest(
    const ManifestFilesDesc& newFilesDesc, const std::vector<std::string>& filesToDelete = {},
    const bool forceLoadManifestFromServer = false );
DATAMODELUTILS_API MR::Expected<std::vector<ManifestFileDesc>> getFilesListFromManifestByType(
    const WebServices::CMSFileType type, const bool forceUpdateFromServer = false );
// get files by file type
DATAMODELUTILS_API MR::Expected<WebServices::CMSFileDownloadResult> getFileFromCaseByTypeFromManifest(
    const std::filesystem::path& folder, const WebServices::CMSFileType type,
    const bool forceLoadManifestFromServer = false, const bool ignoreLock = false,
    MR::ProgressCallback progressCb = {} );
DATAMODELUTILS_API MR::Expected<std::vector<WebServices::CMSFileDownloadResult>> getFilesFromCaseByTypeFromManifest(
    const std::filesystem::path& folder, const WebServices::CMSFileType type,
    const bool forceLoadManifestFromServer = false, const bool ignoreLock = false,
    MR::ProgressCallback progressCb = {} );

DATAMODELUTILS_API MR::Expected<void> deleteFileFromServerWithUpdatingManifest(
    const WebServices::CMSFile& file, const bool forceLoadManifestFromServer = false,
    MR::ProgressCallback progressCb = {} );
DATAMODELUTILS_API MR::Expected<void> deleteFilesFromServerWithUpdatingManifest(
    const std::vector<WebServices::CMSFile>& files, const bool forceLoadManifestFromServer = false,
    MR::ProgressCallback progressCb = {} );

DATAMODELUTILS_API MR::Expected<std::vector<WebServices::CMSFileInfo>> findCaseFilesOnServer(
    const std::string& codeCMSId, const std::string& searchTerm = {},
    std::function<bool( const WebServices::CMSFileInfo& )> pickPredicate = []( const WebServices::CMSFileInfo& )
    { return true; } );
// The same without waiting, in every build: the pages come one after another in callbacks - @p pickPredicate is asked
// about the files of each as it comes, in @p order - and @p onDone gets the files picked on the main thread. A page
// that does not come ends the listing with what the pages before it gave, as a whole one ends: @p onPageFailed is
// told why before @p onDone, for a caller that shows it
DATAMODELUTILS_API void findCaseFilesOnServerAsync(
    const std::string& codeCMSId, const std::string& searchTerm,
    std::function<bool( const WebServices::CMSFileInfo& )> pickPredicate,
    std::function<void( const MR::Expected<std::vector<WebServices::CMSFileInfo>>& files )> onDone,
    const WebServices::CaseFilesOrder order = WebServices::CaseFilesOrder::UpdatedDesc,
    std::function<void( const std::string& error )> onPageFailed = {} );
// extension with . in lowercase (.png, .jpeg, .zip)
DATAMODELUTILS_API MR::Expected<std::vector<WebServices::CMSFileInfo>> findCaseFilesOnServerByExtension(
    const std::string& codeCMSId, const std::string& extension );
DATAMODELUTILS_API MR::Expected<std::vector<WebServices::CMSFileInfo>> findCaseFilesOnServerByExtensions(
    const std::string& codeCMSId, const std::vector<std::string>& extensions );

// functions for get files from case on server
// if ignoreLock is true we can download files from locked case
DATAMODELUTILS_API MR::Expected<WebServices::CMSFileDownloadResult> getFileFromCaseOnServerSync(
    const std::string& cloudId, const std::filesystem::path& folder, const std::string& fileServerPath,
    const bool ignoreLock = false, MR::ProgressCallback progressCb = {} );
DATAMODELUTILS_API MR::Expected<std::vector<WebServices::CMSFileDownloadResult>> getFilesFromCaseOnServerSync(
    const std::string& cloudId, const std::filesystem::path& folder, const std::vector<std::string>& fileServerPaths,
    const bool ignoreLock = false, MR::ProgressCallback progressCb = {} );
DATAMODELUTILS_API void getFileFromCaseOnServerAsync(
    const std::string& cloudId, const std::filesystem::path& folder, const std::string& fileServerPath,
    WebServices::PostCMSDownloadCallback postCallback, const bool ignoreLock = false,
    MR::ProgressCallback progressCb = {} );

MR::Expected<WebServices::CMSFile> saveFileToCaseOnServerSync(
    const std::string& cloudId, const WebServices::UploadFileData& fileData, const bool ignoreLock = false,
    MR::ProgressCallback progressCb = {} );
MR::Expected<std::vector<WebServices::CMSFile>> saveFilesToCaseOnServerSync(
    const std::string& cloudId, const std::vector<WebServices::UploadFileData>& filesData,
    const bool ignoreLock = false, MR::ProgressCallback progressCb = {} );
// The same without waiting, for the single threaded wasm build, which may not wait on its only thread: @p onDone gets
// the files on the main thread. It always uploads to the CMS - the local service of the desktop is the Sync's alone
void saveFilesToCaseOnServerAsync(
    const std::string& cloudId, const std::vector<WebServices::UploadFileData>& filesData, const bool ignoreLock,
    WebServices::PostCMSUploadFilesCallback onDone, const MR::ProgressCallback& progressCb = {} );
void saveFileToCaseOnServerAsync(
    const std::string& cloudId, const WebServices::UploadFileData& fileData, const bool ignoreLock,
    std::function<void( const MR::Expected<WebServices::CMSFile>& saved )> onDone,
    const MR::ProgressCallback& progressCb = {} );

////////////////////////////////////////////////////////////////////////////
// common functions for work with already opened case ( local or on server )

DATAMODELUTILS_API MR::Expected<std::vector<WebServices::CMSFileInfo>> findCaseFiles(
    const std::string& searchTerm = {},
    std::function<bool( const WebServices::CMSFileInfo& )> pickPredicate = []( const WebServices::CMSFileInfo& )
    { return true; } );
// extension with . in lowercase (.png, .jpeg, .zip)
DATAMODELUTILS_API MR::Expected<std::vector<WebServices::CMSFileInfo>> findCaseFilesByExtension(
    const std::string& extension );
DATAMODELUTILS_API MR::Expected<std::vector<WebServices::CMSFileInfo>> findCaseFilesByExtensions(
    const std::vector<std::string>& extensions );

// Folders AI jobs write their outputs into: articulation/{jobUid}, segmentation/{jobUid}; not user's files
DATAMODELUTILS_API bool isServiceJobFile( const std::string& key );

DATAMODELUTILS_API MR::Expected<WebServices::CMSFileDownloadResult> getFileFromCaseSync(
    const std::filesystem::path& folder, const std::string& fileServerPath, const bool ignoreLock = false,
    MR::ProgressCallback progressCb = {} );
DATAMODELUTILS_API MR::Expected<std::vector<WebServices::CMSFileDownloadResult>> getFilesFromCaseSync(
    const std::filesystem::path& folder, const std::vector<std::string>& fileServerPaths, const bool ignoreLock = false,
    MR::ProgressCallback progressCb = {} );
// Finds the files of the open case by extension and downloads them into folder; none found is no error.
// pickPredicate, if set, chooses by server path which of found files get downloaded
DATAMODELUTILS_API MR::Expected<std::vector<WebServices::CMSFileDownloadResult>> getFilesByExtensionsSync(
    const std::vector<std::string>& extensions, const std::filesystem::path& folder, const bool ignoreLock = false,
    const std::function<bool( const WebServices::CMSFileInfo& )>& pickPredicate = {},
    const MR::ProgressCallback& progressCb = {} );

// Saves files into the opened case and waits: a worker thread, or the single-threaded wasm - for a case from the
// CMS the main thread of a multithreaded build is refused, as waiting for the upload would freeze it
DATAMODELUTILS_API MR::Expected<void> saveFileToCaseSync(
    const SaveFileData& fileData, const bool ignoreLock = false, MR::ProgressCallback progressCb = {} );
DATAMODELUTILS_API MR::Expected<void> saveFileToCaseSync(
    const std::filesystem::path& filePath, const bool ignoreLock = false, MR::ProgressCallback progressCb = {} );
DATAMODELUTILS_API MR::Expected<void> saveFilesToCaseSync(
    const std::vector<SaveFileData>& filesData, const bool ignoreLock = false, MR::ProgressCallback progressCb = {} );
DATAMODELUTILS_API MR::Expected<void> saveFilesToCaseSync(
    const std::vector<std::filesystem::path>& filePaths, const bool ignoreLock = false,
    MR::ProgressCallback progressCb = {} );

// Takes the files over into folder - moved where allowDeleteSourceFile, copied otherwise - for a save that runs
// after the caller may have removed its own; returns them as they are to be saved from there
DATAMODELUTILS_API MR::Expected<std::vector<SaveFileData>> stageFilesToFolder(
    const std::filesystem::path& folder, const std::vector<SaveFileData>& filesData );

} // namespace CaseManagement
