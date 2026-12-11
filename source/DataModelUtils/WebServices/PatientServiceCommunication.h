#pragma once
#include "../exports.h"

#include "CMSCommunication.h"

namespace WebServices
{

namespace PatientService
{

// Revision the uploaded files belong to, the portal shows it in the link and in the sharing history.
// Optional: files unrelated to any revision go through the same API and leave it empty.
struct UploadRevisionInfo
{
    std::string uid;
    std::string name;
};

// return public token for download files

// What completion of upload answers: token patient viewer opens files by, and link to it
struct UploadedPreview
{
    std::string publicToken;
    std::string patientViewerLink;
};

DATAMODELUTILS_API MR::Expected<UploadedPreview> uploadFile(
    const std::string& codeCMSId, const UploadFileData& fileData, const UploadRevisionInfo& revision = {},
    const MR::ProgressCallback& progressCb = {} );

DATAMODELUTILS_API MR::Expected<UploadedPreview> uploadFiles(
    const std::string& codeCMSId, const std::vector<UploadFileData>& filesData, const UploadRevisionInfo& revision = {},
    const MR::ProgressCallback& progressCb = {} );
using PostUploadFilesCallback = std::function<void( const MR::Expected<UploadedPreview>& uploaded )>;
// The same without waiting, in every build: the urls, the files one after another and the completion come back in
// callbacks, and @p onDone gets the token and the link on the main thread. The urls and the completion go by
// sendRequestWithoutWaiting with the session's token - one that cannot be had comes as their failed response -, a
// file by uploadFileAsync
DATAMODELUTILS_API void uploadFilesAsync(
    const std::string& codeCMSId, const std::vector<UploadFileData>& filesData, const UploadRevisionInfo& revision,
    PostUploadFilesCallback onDone, const MR::ProgressCallback& progressCb = {} );

struct FileData
{
    std::string filePath;
    std::string url;
    MLHELPERS_REFLECTED((filePath)(url))
};
// The files the link opens, each with the url to download it by. A worker: it waits for the answer
DATAMODELUTILS_API MR::Expected<std::vector<FileData>> getFilesData(
    const std::string& codeCMSId, const std::string& publicToken );
// The same without waiting, for the single threaded build: @p onDone gets the answer on the main thread
DATAMODELUTILS_API void getFilesDataAsync(
    const std::string& codeCMSId, const std::string& publicToken,
    std::function<void( const MR::Expected<std::vector<FileData>>& files )> onDone );

} // namespace PatientService

} // namespace WebServices
