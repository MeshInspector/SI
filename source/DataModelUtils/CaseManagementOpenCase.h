#pragma once
#include "exports.h"

#include "CaseManagementRevisions.h"
#include "CaseManagementStatus.h"
#include "MainThread.h"
#include "ProgressStages.h"
#include "WebServices/CMSCommunication.h"

#include "DataModel/Case.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace MR
{
class UniqueTemporaryFolder;
}

namespace CaseManagement
{

// Opening a case splits in two: the long read, which any thread may do, and putting it into the case,
// which is main thread only - it releases the objects of the case that was open before.
// ParsedCase carries the result of the first half into the second.
struct ParsedCase
{
    DataModel::CaseTree caseTree;
    std::filesystem::path fileName;
    std::filesystem::path caseFolder;
    DataModel::CaseFileType caseFileType = DataModel::CaseFileType::Default;
};

// Any thread: reads the file, touches neither the case nor the scene.
DATAMODELUTILS_API MR::Expected<ParsedCase> readCase(
    const std::filesystem::path& path, const DataModel::CaseFileType caseFileType, const bool openCaseLocally,
    const MR::ProgressCallback& progressCb = {} );
// Main thread only: puts the parsed case into the model and attaches it to the scene.
DATAMODELUTILS_API MR::Expected<void> attachCase( const ParsedCase& parsed, const bool sendSignal = false );
// Main thread only: the server owns the card of the case, so the metadata of the open case takes from it what may
// have changed since the file was written - names, comment, status, the date of creation, the parent case. A field the
// card leaves unset is kept as the case stores it
DATAMODELUTILS_API void updateMetadataFromServer( const WebServices::CaseDataResult& desc );
// Thread that may wait: links of case @p cloudId from server. None when request fails, logged, and in doctor viewer,
// which shows none of them
DATAMODELUTILS_API std::optional<WebServices::ApplicationLinks> getApplicationLinksSync( const std::string& cloudId );
// Thread that owns the case: writes links into metadata of open case. Link not given keeps the one case has
DATAMODELUTILS_API void setApplicationLinks( const std::optional<WebServices::ApplicationLinks>& links );

// Any thread: reads the case into the model and does NOT attach it to the scene - for batch tools that only
// compute over a case. The model is filled through mainThread. Failures are returned, not notified.
DATAMODELUTILS_API MR::Expected<void> loadCaseSync(
    const std::filesystem::path& path, const DataModel::CaseFileType caseFileType, const bool openCaseLocally,
    const Threading::MainThread& mainThread, const MR::ProgressCallback& progressCb = {} );
// Any thread: the same, and attaches the case to the scene.
DATAMODELUTILS_API MR::Expected<void> openCaseSync(
    const std::filesystem::path& path, const DataModel::CaseFileType caseFileType, const bool openCaseLocally,
    const Threading::MainThread& mainThread, const bool sendSignal = false,
    const MR::ProgressCallback& progressCb = {} );
// The file of a case downloaded before its opening began
struct DownloadedCaseFile
{
    WebServices::CMSFileDownloadResult download;
    bool isPreview = false; // the doctor's preview, or false for the case file it fell back to
    std::shared_ptr<MR::UniqueTemporaryFolder> folder; // holds the file until it is read
};
// A worker: the file of a case of the CMS into a temporary folder of its own - the doctor's preview when asked for,
// under its old name if need be, or else the case file
DATAMODELUTILS_API MR::Expected<DownloadedCaseFile> downloadCaseFileFromServerSync(
    const std::string& cloudId, const bool previewFile, const bool ignoreLock,
    const MR::ProgressCallback& progressCb = {} );
using OnCaseFileDownloaded = std::function<void( const MR::Expected<DownloadedCaseFile>& downloaded )>;
// The same without waiting, for wasm: @p onDone on the main thread
DATAMODELUTILS_API void downloadCaseFileFromServerAsync(
    const std::string& cloudId, const bool previewFile, const bool ignoreLock, OnCaseFileDownloaded onDone,
    const MR::ProgressCallback& progressCb = {} );
// What opening a case of the CMS takes from the server, fetched ahead of the opening (CasePrefetch) and only read -
// nothing is locked, saved or deleted. What is missing the opening fetches itself
struct PrefetchedCase
{
    std::optional<DownloadedCaseFile> file;
    std::string fileError; // why there is no file
    // with technical.OpenCase.MergeRevisions only; none when they could not be listed
    std::optional<PrefetchedRevisions> revisions;
    bool canceled = false; // whoever showed its progress stopped it: the opening ends
};
using OnCasePrefetched = std::function<void( const PrefetchedCase& prefetched )>;
// What to open from the server; how the opening is waited for and reported is the caller's
struct OpenCaseFromServerParams
{
    // the case card as the server has it: opening refreshes CaseMetadata from it, so the caller
    // passes the result it has already fetched instead of only the code
    WebServices::CaseDataResult desc;
    bool previewFile = false; // the doctor's preview rather than the case file
    // open without locking case, as viewer does; nothing is then written to server - merged case is not saved
    bool ignoreLock = false;
    CloneAfterOpen cloneAfterOpen;
    std::optional<PrefetchedCase> prefetched; // what it holds is not fetched again
};
// Case opened from server
struct OpenedFromServer
{
    std::string warning; // for user, empty when there is none
    bool locked = false; // by this opening: whoever opened gives lock back; false when it was held already
};
// Worker: locks case, downloads it unless params.prefetched has it, attaches it on main thread, merges in revisions
// of other people and, holding lock, saves what that changed, then CaseOpened. Failing, it gives lock back and sends
// CasePostClosed
DATAMODELUTILS_API MR::Expected<OpenedFromServer> openCaseFromServerSync(
    const OpenCaseFromServerParams& params, const Threading::MainThread& mainThread,
    const OnProgressStage& onStage = {}, const MR::ProgressCallback& progressCb = {} );
// The same for the single-threaded build, which may not wait on the main thread, and for a preview only - fatal
// otherwise: the file, the revisions and the summary come by callbacks, nothing is saved or deleted on the server,
// and onDone gets the end on the main thread
DATAMODELUTILS_API void openCaseFromServerAsync(
    const OpenCaseFromServerParams& params, const Threading::MainThread& mainThread,
    std::function<void( const MR::Expected<std::string>& opened )> onDone, const OnProgressStage& onStage = {},
    const MR::ProgressCallback& progressCb = {} );
// Why a case was not restored from its autosave copy
struct RestoreFromBackupError
{
    std::string error; // translated
    // the copy cannot be read or opened, and never will be; false: the lock of the case was not taken, the copy holds
    bool copyUnreadable = false;
};
// A worker, as opening a case from the server is: the case of the CMS whose @p card is given is locked, the copy in
// @p folder read, attached on the main thread with its metadata taken from the card, the revisions others uploaded
// meanwhile merged in with their statuses and @p cloneAfterOpen made, and CaseOpened sent. Unlike opening it touches
// nothing on the server: no older file is deleted and the case is not saved - the user may only look at the copy.
// Without a card the copy is a local case's: nothing is locked, taken or merged. The value is a warning, empty when
// there is none; failing, the lock is given back and, for a case of the CMS, CasePostClosed sent
DATAMODELUTILS_API MR::Expected<std::string, RestoreFromBackupError> restoreCaseFromBackupSync(
    const std::filesystem::path& folder, const std::optional<WebServices::CaseDataResult>& card,
    const CloneAfterOpen& cloneAfterOpen, const Threading::MainThread& mainThread, const OnProgressStage& onStage = {},
    const MR::ProgressCallback& progressCb = {} );
// Closes the open case. On the main thread, through @p mainThread: the history and the stages go, CaseClosed is
// heard; then, where this runs, a case of the CMS has its lock given back (@p unlockAfterClose) and its status set
// (@p setCaseStatus) - a failure of either only logged, the case is closed all the same; then, on the main thread
// again, the case is reset and CasePostClosed heard. Meant for a worker, so that no request waits on the main thread
DATAMODELUTILS_API void closeCaseSync(
    const bool unlockAfterClose, const std::optional<CaseManagement::CaseStatus> setCaseStatus,
    const Threading::MainThread& mainThread );
// closeCaseSync right where it is called, both requests waited for there: a console, and the callers on the main
// thread of a window not moved to closeCaseWithProgress yet
DATAMODELUTILS_API void closeCase(
    const bool unlockAfterClose = true, const std::optional<CaseManagement::CaseStatus> setCaseStatus = {} );

} // namespace CaseManagement
