#pragma once
#include "../exports.h"

namespace WebServices
{

// linkType is kept as a string, not DataModel::CaseLinkType: a type the backend adds later would
// otherwise fail magic_enum lookup and break parsing of the whole case info.
struct CaseLinkedCase
{
    std::string linkType;
    std::string caseCode;
    MLHELPERS_REFLECTED((linkType)(caseCode))
};

struct CaseDataResult
{
    std::string code;
    std::optional<std::string> caseType;
    std::optional<std::string> caseName;
    std::optional<std::string> doctorFirstName;
    std::optional<std::string> doctorLastName;
    std::optional<std::string> patientFirstName;
    std::optional<std::string> patientLastName;
    std::optional<std::string> externalId;
    std::optional<std::string> description;
    bool isLocked;
    std::optional<std::string> lockedByUid;
    std::optional<std::string> lockedAt;
    std::optional<std::string> createdAt;
    std::optional<std::string> updatedAt;
    std::optional<std::string> status;
    bool isSyncing;
    std::optional<std::string> syncStartedByUid;
    std::optional<std::string> accountName;
    std::optional<std::string> accountUid;
    std::vector<CaseLinkedCase> linkedCases;
    MLHELPERS_REFLECTED((code)(doctorFirstName)(doctorLastName)(patientFirstName)(patientLastName)(externalId)(isLocked)(lockedByUid)(lockedAt)(createdAt)(updatedAt)(caseName)(caseType)(description)(status)(isSyncing)(syncStartedByUid)(accountName)(accountUid)(linkedCases))
};

struct CaseLockResult
{
    std::string caseCode;
    bool isLocked;
    bool canBeUnlocked;
    bool isAlreadyLockedByCurrentUser;
    bool isSyncing;
    bool isSyncedByCurrentUser;
    bool canSyncingBeInterrupted;
    bool canBeModified;
    MLHELPERS_REFLECTED((caseCode)(isLocked)(canBeUnlocked)(isAlreadyLockedByCurrentUser)(isSyncing)(isSyncedByCurrentUser)(canSyncingBeInterrupted)(canBeModified))
};

enum class CMSFileType
{
    Case,
    Manifest,
    Export,
    Attachment,
    JawScanUpper,
    JawScanLower,
    OriginalJawScanUpper,
    OriginalJawScanLower,
    CBCTScan,
    LibraryTeeth,
    LibraryAttachments,
    SupplementaryFile,
    FixtureBase,
};

struct CMSFileDescription
{
    CMSFileType type;
    std::string description; // description as text
    Json::Value descriptionJson; // description as raw json
    int version = 1;
    std::string uuid;
    std::string checksum;
    MLHELPERS_REFLECTED((type)(description)(version)(descriptionJson)(uuid)(checksum))
};

struct CMSFile
{
    std::string name;
    std::string uuid;
    MLHELPERS_REFLECTED((name)(uuid))
};

struct CMSFileDownloadResult
{
    CMSFile cmsFile;
    std::filesystem::path path;
    std::string status;
    MLHELPERS_REFLECTED((cmsFile)(path)(status))
};

struct CMSFileInfo
{
    std::string uid;
    std::string key;
    std::string status;
    std::string caseCode;
    std::string createdAt;
    std::string updatedAt;
    MLHELPERS_REFLECTED((uid)(key)(status)(caseCode)(createdAt)(updatedAt))
};

struct CMSFilesInfoResult
{
    std::vector<CMSFileInfo> data;
    int totalCount;
    int totalPages;
    int pageNumber;
    bool hasNext = false;
    bool hasPrev = false;
    MLHELPERS_REFLECTED((data)(totalCount)(totalPages)(pageNumber)(hasNext)(hasPrev))
};

struct UploadFileData
{
    std::filesystem::path path;
    std::string pathOnServer; // if empty use path.filename()
};

struct CaseExportChargeResult
{
    std::string caseType;
    float chargedCredits = 0.0;
    float balanceAfter = 0.0;
    MLHELPERS_REFLECTED((caseType)(chargedCredits)(balanceAfter))
};

struct CaseExportResult
{
    std::vector<CaseExportChargeResult> charges;
    MLHELPERS_REFLECTED((charges))
};

struct CaseExportResetResult
{
    std::string caseCode;
    int resetCount = 0;
    MLHELPERS_REFLECTED((caseCode)(resetCount))
};

enum class MeteredAction
{
    AI_ARTICULATION,
    AI_ARTICULATION_GL,
    AI_SEGMENTATION,
    AI_SEGMENTATION_GL,
    AI_CBCT_SEGMENTATION,
    AI_FINAL_POSITION,
};

DATAMODELUTILS_API const char* getMeteredActionName( const MeteredAction action );

struct CaseMeteredActionChargeResult
{
    MeteredAction action;
    float chargedCredits = 0.0;
    float balanceAfter = 0.0;
    MLHELPERS_REFLECTED((action)(chargedCredits)(balanceAfter))
};

struct CaseMeteredActionChargesResult
{
    std::vector<CaseMeteredActionChargeResult> charges;
    MLHELPERS_REFLECTED((charges))
};

struct CaseMeteredActionResult
{
    CaseDataResult caseResult;
    CaseMeteredActionChargesResult billing;
    MLHELPERS_REFLECTED(("case", caseResult)(billing))
};

DATAMODELUTILS_API MR::Expected<CaseDataResult> createCase( const DataModel::CaseMetadata& caseMetadata );
// A case code goes into the URL as one path segment: only ASCII letters, digits, '-' and '_', never empty
DATAMODELUTILS_API bool isWellFormedCaseCode( const std::string_view code );
DATAMODELUTILS_API MR::Expected<CaseDataResult> getCaseInfo( const std::string& codeCMSId );
// The same without waiting, in every build (sendRequestWithoutWaiting with the session's token): @p onDone gets the
// card of the case on the main thread
DATAMODELUTILS_API void getCaseInfoAsync(
    const std::string& codeCMSId, std::function<void( const MR::Expected<CaseDataResult>& caseInfo )> onDone );
// Links of case as server builds them: web application and doctor viewer of deployment the case lives in
struct ApplicationLinks
{
    std::string appLink;
    std::string viewerLink;
};
// GET /v1/cases/{code}/application-links, waited for: for thread that may wait. Link server does not give is empty
DATAMODELUTILS_API MR::Expected<ApplicationLinks> getApplicationLinks( const std::string& codeCMSId );
DATAMODELUTILS_API MR::Expected<CaseDataResult> setCaseStatus(
    const std::string& codeCMSId, const std::string& status );
// The same without waiting, in every build (sendRequestWithoutWaiting with the session's token): @p onDone gets the
// case card on the main thread
DATAMODELUTILS_API void setCaseStatusAsync(
    const std::string& codeCMSId, const std::string& status,
    std::function<void( const MR::Expected<CaseDataResult>& changed )> onDone );

// POST /v1/cases/export to charge credits, returning at once by sendRequestWithoutWaiting, and then the permissions
// are updated the same way. onDone fires once on the UI thread, an error in it forbids the export
using CaseExportCallback = std::function<void( MR::Expected<void> )>;
DATAMODELUTILS_API void chargeCaseExportAsync(
    const std::string& codeCMSId, const std::vector<std::string>& caseTypes, CaseExportCallback onDone = {} );
// The same, waited for on the calling thread through sendRequestAndWait - a worker, or a console, where no command
// loop answers an asynchronous request. The permissions are not updated: whoever goes on working after the charge,
// which may take one away, asks WebAuthorization::updatePermissionsSync
DATAMODELUTILS_API MR::Expected<CaseExportResult> chargeCaseExportSync(
    const std::string& codeCMSId, const std::vector<std::string>& caseTypes );

// POST /v1/cases/{code}/exports/reset, returning at once by sendRequestWithoutWaiting; callback fires on UI thread
// with result or error.
using ResetCaseExportCounterCallback = std::function<void( MR::Expected<CaseExportResetResult> )>;
DATAMODELUTILS_API void resetCaseExportCounterAsync(
    const std::string& codeCMSId, ResetCaseExportCounterCallback callback );
// Order the server lists the files of a case in: by the key of a file, by the time it was last written, by the time
// it was created - the pages of a listing follow one another in it
enum class CaseFilesOrder
{
    KeyAsc,
    KeyDesc,
    UpdatedAsc,
    UpdatedDesc,
    CreatedAsc,
    CreatedDesc
};
// What part of the list of the files of a case is asked for: which page, of how many files - the server's own
// where not set - and in what order
struct CaseFilesListParams
{
    std::optional<int> page;
    std::optional<int> pageSize;
    CaseFilesOrder order = CaseFilesOrder::UpdatedDesc;
};
DATAMODELUTILS_API MR::Expected<CMSFilesInfoResult> getCaseFilesList(
    const std::string& codeCMSId, const std::string& searchTerm = {}, const CaseFilesListParams& params = {} );
// The same without waiting, in every build (sendRequestWithoutWaiting with the session's token): @p onDone gets the
// page on the main thread
DATAMODELUTILS_API void getCaseFilesListAsync(
    const std::string& codeCMSId, const std::string& searchTerm, const CaseFilesListParams& params,
    std::function<void( const MR::Expected<CMSFilesInfoResult>& files )> onDone );
DATAMODELUTILS_API MR::Expected<CaseDataResult> setCaseStatusApproval(
    const std::string& codeCMSId, const std::string& status );
// The same without waiting, in every build (sendRequestWithoutWaiting with the session's token): @p onDone gets the
// case card on the main thread
DATAMODELUTILS_API void setCaseStatusApprovalAsync(
    const std::string& codeCMSId, const std::string& status,
    std::function<void( const MR::Expected<CaseDataResult>& changed )> onDone );

// Service that case files are asked from: CMS, or one speaking same API (Local Cache Service)
struct CaseFilesService
{
    std::string casesUrl; // case code follows it
    std::optional<bool> ignoreLock; // sent with requests only when set
    bool tokenRequired = true; // false: request goes out without token too, so local service serves its cache offline
    std::optional<int> downloadUrlsTimeoutMs; // for service that fetches files itself before it answers
    // false: errors of its requests come raw and unlogged, for caller that logs them and goes on to another service;
    // failed transfer of file itself is still logged by function that transfers it
    bool errorsForUser = true;
};

struct S3FileDataResult
{
    std::string uid;
    std::string filePath;
    std::string url;
    // not every service sends these two
    std::optional<int> expiresIn;
    std::optional<std::string> status;
    MLHELPERS_REFLECTED((uid)(filePath)(url)(expiresIn)(status))
};

DATAMODELUTILS_API MR::Expected<S3FileDataResult> getS3FileDataByUid(
    const std::string& codeCMSId, const std::string& fileUid, const bool ignoreLock );

DATAMODELUTILS_API MR::Expected<void> uploadFile(
    const std::filesystem::path& filePath, const std::string& url, MR::ProgressCallback progressCb = {} );
// The same without waiting, in every build: @p onDone gets the answer of S3 on the main thread. Wasm sends it
// asynchronously and holds no worker; the desktop makes the request and waits for it on one, since making it may fetch
// a root certificate. A signed url needs no token, and none is asked for. Where it reports its progress, that stops
// the upload once the application is ending; one that reports none is not stopped
DATAMODELUTILS_API void uploadFileAsync(
    const std::filesystem::path& filePath, const std::string& url,
    const std::function<void( const MR::Expected<void>& uploaded )>& onDone,
    const MR::ProgressCallback& progressCb = {} );

// return file name on server and uid
DATAMODELUTILS_API MR::Expected<CMSFile> uploadFileToServerSync(
    const std::string& codeCMSId, const std::filesystem::path& filePath, const bool ignoreLock = false,
    const MR::ProgressCallback& progressCb = {} );
DATAMODELUTILS_API MR::Expected<std::vector<CMSFile>> uploadFilesToServerSync(
    const std::string& codeCMSId, const std::vector<std::filesystem::path>& filePaths, const bool ignoreLock = false,
    const MR::ProgressCallback& progressCb = {} );
DATAMODELUTILS_API MR::Expected<CMSFile> uploadFileToServerSync(
    const std::string& codeCMSId, const UploadFileData& fileData, const bool ignoreLock = false,
    const MR::ProgressCallback& progressCb = {} );
DATAMODELUTILS_API MR::Expected<std::vector<CMSFile>> uploadFilesToServerSync(
    const std::string& codeCMSId, const std::vector<UploadFileData>& fileData, const bool ignoreLock = false,
    const MR::ProgressCallback& progressCb = {} );
using PostCMSUploadFilesCallback = std::function<void( const MR::Expected<std::vector<CMSFile>>& uploaded )>;
// The same without waiting, in every build: the urls, the files one after another and the completion come back in
// callbacks, and @p onDone gets the files on the main thread. No request of it is sent by a setAsync( true ) of its
// own: the urls and the completion go by sendRequestWithoutWaiting with the session's token - one that cannot be had
// comes as their failed response -, a file by uploadFileAsync
DATAMODELUTILS_API void uploadFilesToServerAsync(
    const std::string& codeCMSId, const std::vector<UploadFileData>& filesData, const bool ignoreLock,
    PostCMSUploadFilesCallback onDone, const MR::ProgressCallback& progressCb = {} );

// timeot 10 min by default
using PostDownloadCallback = std::function<void( const std::filesystem::path& filePath, const std::string& error )>;
struct DownloadParams
{
    std::string url;
    std::filesystem::path filePath;
    bool async = false;
    PostDownloadCallback postCollback = nullptr;
    std::string token;
    MR::ProgressCallback progressCb = nullptr;
    std::optional<int> timeout;
    /// query of the url, for a service that asks for the file by an id rather than by a path
    std::unordered_map<std::string, std::string> parameters;
    /// how the request is named in the log; the default says where it goes
    std::string logName;
};
// Downloads the file and waits for it: what the server answered wrong comes back as the error.
// Params that ask for `async` are a mistake of the caller and end the application - what wants to be
// asynchronous takes the void overload below, which answers through `postCollback` instead
DATAMODELUTILS_API MR::Expected<void> downloadFileSync( const DownloadParams& params );
// The same, for a caller that has nothing to say beyond the url and the file
DATAMODELUTILS_API MR::Expected<void> downloadFile(
    const std::string& url, const std::filesystem::path& filePath, const std::string& token = {},
    MR::ProgressCallback progressCb = {}, const std::optional<int> timeout = {} );
DATAMODELUTILS_API void downloadFile( const DownloadParams& params );

// if ignoreLock true we can download file from locked case
DATAMODELUTILS_API MR::Expected<std::vector<S3FileDataResult>> getFilesDataFromServer(
    const std::string& codeCMSId, const std::vector<std::string>& filePathsOnServer, const bool ignoreLock );
// Where a file of a case downloaded by @p url goes in @p folder, and what the server says of it: a file at
// { path/subpath/filename } on the server is saved as { folder/filename }
DATAMODELUTILS_API CMSFileDownloadResult
downloadResultOf( const std::filesystem::path& folder, const S3FileDataResult& url );
using OnFilesData = std::function<void( const MR::Expected<std::vector<S3FileDataResult>>& urls )>;
// The same without waiting, for wasm: @p onDone gets the urls, in the order asked for, on the main thread
DATAMODELUTILS_API void getFilesDataFromServerAsync(
    const std::string& codeCMSId, const std::vector<std::string>& filePathsOnServer, const bool ignoreLock,
    OnFilesData onDone );
DATAMODELUTILS_API MR::Expected<CMSFileDownloadResult> downloadFileFromServerSync(
    const std::string& codeCMSId, const std::filesystem::path& folder, const std::string& filePathOnServer,
    const bool ignoreLock = false, const MR::ProgressCallback& progressCb = {} );
using PostCMSDownloadCallback =
    std::function<void( const std::optional<CMSFileDownloadResult>& result, const std::string& error )>;
DATAMODELUTILS_API void downloadFileFromServerAsync(
    const std::string& codeCMSId, const std::filesystem::path& folder, const std::string& filePathOnServer,
    const bool ignoreLock = false, const MR::ProgressCallback& progressCb = {}, PostCMSDownloadCallback = {} );

// Uploads files of case through @p service and waits: urls, files, completion
DATAMODELUTILS_API MR::Expected<std::vector<CMSFile>> uploadFilesToServiceSync(
    const CaseFilesService& service, const std::string& codeCMSId, const std::vector<UploadFileData>& filesData,
    const MR::ProgressCallback& progressCb = {} );
// Downloads files of case through @p service into @p folder and waits
DATAMODELUTILS_API MR::Expected<std::vector<CMSFileDownloadResult>> downloadFilesFromServiceSync(
    const CaseFilesService& service, const std::string& codeCMSId, const std::filesystem::path& folder,
    const std::vector<std::string>& filePathsOnServer, const MR::ProgressCallback& progressCb = {} );

DATAMODELUTILS_API MR::Expected<std::vector<CMSFileDownloadResult>> downloadFilesFromServerSync(
    const std::string& codeCMSId, const std::filesystem::path& folder,
    const std::vector<std::string>& filePathsOnServer, const bool ignoreLock = false,
    const MR::ProgressCallback& progressCb = {} );
using PostCMSDownloadFilesCallback =
    std::function<void( const MR::Expected<std::vector<CMSFileDownloadResult>>& downloaded )>;
// The same without waiting, for wasm - the single threaded build, and the workers of TaskManager in both: the urls and
// then the files, one after another, come back in callbacks, and @p onDone gets the files on the main thread
DATAMODELUTILS_API void downloadFilesFromServerAsync(
    const std::string& codeCMSId, const std::filesystem::path& folder,
    const std::vector<std::string>& filePathsOnServer, const bool ignoreLock, PostCMSDownloadFilesCallback onDone,
    const MR::ProgressCallback& progressCb = {} );
DATAMODELUTILS_API MR::Expected<CMSFileDownloadResult> downloadFileFromServerByUidSync(
    const std::string& codeCMSId, const std::filesystem::path& folder, const std::string& uid,
    const bool ignoreLock = false, const MR::ProgressCallback& progressCb = {} );

DATAMODELUTILS_API MR::Expected<void> deleteFileOnServerByUid(
    const std::string& codeCMSId, const std::string& fileUid );
DATAMODELUTILS_API MR::Expected<void> deleteFilesOnServerByUid(
    const std::string& codeCMSId, const std::vector<std::string>& fileUids,
    const MR::ProgressCallback& progressCb = {} );
DATAMODELUTILS_API MR::Expected<void> deleteFileOnServer(
    const std::string& codeCMSId, const std::string& pathOnServer );
DATAMODELUTILS_API MR::Expected<void> deleteFilesOnServer(
    const std::string& codeCMSId, const std::vector<std::string>& pathsOnServer );

// if accountId empty - search for all users
DATAMODELUTILS_API MR::Expected<std::vector<CaseDataResult>> getCasesList(
    const std::string& searchQuery, const std::string& accountUid = {}, const std::optional<int> pageSize = {} );
DATAMODELUTILS_API MR::Expected<std::vector<CaseDataResult>> getCasesByName(
    const std::string& caseNAme, const std::string& accountUid = {} );
DATAMODELUTILS_API MR::Expected<std::vector<CaseDataResult>> getCasesByExternalId(
    const std::string& externalId, const std::string& accountUid = {} );

DATAMODELUTILS_API MR::Expected<CaseLockResult> lockCase( const std::string& codeCMSId );
DATAMODELUTILS_API MR::Expected<void> unlockCase( const std::string& codeCMSId );
DATAMODELUTILS_API MR::Expected<CaseLockResult> getLockCaseInfo( const std::string& codeCMSId );
// Codes of cases being synced through LCS now (GET /v1/cases/syncing). Returns at once; @p onDone gets them on main
// thread
DATAMODELUTILS_API void findSyncingCasesAsync(
    std::function<void( const MR::Expected<std::vector<std::string>>& codes )> onDone );

DATAMODELUTILS_API MR::Expected<void> revisionReject(
    const std::string& codeCMSId, const std::string& revisionName, const std::string& revisionUid );
// The same without waiting, in every build (sendRequestWithoutWaiting with the session's token): @p onDone gets the
// answer on the main thread
DATAMODELUTILS_API void revisionRejectAsync(
    const std::string& codeCMSId, const std::string& revisionName, const std::string& revisionUid,
    std::function<void( const MR::Expected<void>& saved )> onDone );
// The same event for the setup that was accepted: the approval status of the case is a state, this is
// what happened to one of its revisions, and the web panel is told of both
DATAMODELUTILS_API MR::Expected<void> revisionApprove(
    const std::string& codeCMSId, const std::string& revisionName, const std::string& revisionUid );
DATAMODELUTILS_API void revisionApproveAsync(
    const std::string& codeCMSId, const std::string& revisionName, const std::string& revisionUid,
    std::function<void( const MR::Expected<void>& saved )> onDone );

DATAMODELUTILS_API MR::Expected<std::string> generatePublicToken( const std::string& codeCMSId );

DATAMODELUTILS_API MR::Expected<CaseMeteredActionResult> performMeteredAction(
    const std::string& codeCMSId, const MeteredAction action );

DATAMODELUTILS_API MR::Expected<CaseMeteredActionResult> chargeMeteredAction(
    const std::string& codeCMSId, const MeteredAction action );

} // namespace WebServices
