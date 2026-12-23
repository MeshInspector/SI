#pragma once
#include "exports.h"

#include "MainThread.h"
#include "ProgressStages.h"

#include "DataModel/Case.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace MR
{
class UniqueTemporaryFolder;
}

namespace WebServices
{
struct CaseDataResult;
struct CMSFileDownloadResult;
struct CMSFileInfo;
struct S3FileDataResult;
} // namespace WebServices

namespace CaseManagement
{

struct RevisionSummaryInfo
{
    Json::Value json;
    std::string updatedAt;
};

// A copy of a revision the case is to be opened with, asked for by the url the application was started on.
// It is made where the revisions of other people are merged in - before the case is saved and before anyone
// hears that it is open, so the list of revisions a subscriber sees is the final one
struct CloneAfterOpen
{
    std::string parentUid; // empty: nothing to clone
    std::string newName; // empty: the name is generated
    // Called with the copy once it stands in the case, before it is saved. Whoever asked gets to show it
    std::function<void( const std::shared_ptr<DataModel::JawPair>& )> onCloned;
    // Called instead when there is no copy, with the reason already translated: the case opens either way,
    // and only whoever asked for the copy has a screen to say it on
    std::function<void( const std::string& error )> onFailed;
};

// Uid of revision from name of its file on server, "…_revision_<time>_<uid>.sir"; empty for other files
DATAMODELUTILS_API std::string revisionUidFromFileName( const std::string& pathOnServer );

// Saves the revision of @p revisionUid to its own file and puts it into the case - uploads it for a case of the CMS,
// setting a NEW case IN_PROGRESS; the upload cannot be canceled
DATAMODELUTILS_API MR::Expected<void> exportRevisionSync(
    const std::string& revisionUid, const OnProgressStage& onStage = {}, const MR::ProgressCallback& progressCb = {} );
// The same for the single threaded build, which may not wait on its only thread: the file is written at once, its
// upload and the status come back in callbacks, and @p onDone gets the end on the main thread
DATAMODELUTILS_API void exportRevisionAsync(
    const std::string& revisionUid, std::function<void( const MR::Expected<void>& exported )> onDone,
    const OnProgressStage& onStage = {}, const MR::ProgressCallback& progressCb = {} );
// Downloads the revision file into a temporary folder and merges it into the open case on the main thread
DATAMODELUTILS_API MR::Expected<void> importRevisionSync(
    const WebServices::CMSFileInfo& desc, const Threading::MainThread& mainThread,
    const MR::ProgressCallback& progressCb = {} );
// A worker: merges into the open case the revisions from the server it does not hold yet - taken from @p
// downloadedAhead where they came ahead, downloaded otherwise - and, with saveCaseAfterMerge, saves what that or the
// copy cloneAfterOpen asks for changed, then deletes the merged files from the server. A download or a save that fails
// is only logged and told to cloneAfterOpen.onFailed. Without the save the copy goes up on its own by
// exportRevisionSync - the doctor viewer, which opens a preview of the case
DATAMODELUTILS_API void mergeRevisionsSync(
    const std::vector<WebServices::CMSFileInfo>& revisionsFiles, const bool lockRevision,
    const RevisionSummaryInfo& revisionsSummaryJson,
    const std::vector<WebServices::CMSFileDownloadResult>& downloadedAhead, const bool saveCaseAfterMerge,
    const CloneAfterOpen& cloneAfterOpen, const Threading::MainThread& mainThread, const OnProgressStage& onStage = {},
    const MR::ProgressCallback& progressCb = {} );
// The same on the main thread without waiting, for the single threaded build, which opens a preview only: the case is
// never saved and no merged file is deleted. The revisions come by callbacks, merge on the main thread, and the copy
// the url asked for goes up through exportRevisionAsync; @p onDone when all is done, failures only logged and told to
// cloneAfterOpen.onFailed
DATAMODELUTILS_API void mergeRevisionsAsync(
    const std::vector<WebServices::CMSFileInfo>& revisionsFiles, const bool lockRevision,
    const RevisionSummaryInfo& revisionsSummaryJson,
    const std::vector<WebServices::CMSFileDownloadResult>& downloadedAhead, const CloneAfterOpen& cloneAfterOpen,
    std::function<void()> onDone, const OnProgressStage& onStage = {}, const MR::ProgressCallback& progressCb = {} );
DATAMODELUTILS_API MR::Expected<void> deleteRevision(
    const std::string& cloudId, const std::string& revisionUid, std::function<void()> callbackAfter = nullptr );
DATAMODELUTILS_API MR::Expected<void> deleteAllRevisions(
    const std::string& cloudId, std::function<void()> callbackAfter = nullptr );
// Writes the statuses of the revisions of the open case to its summary file and saves it to the case, uploading it
// for a case of the CMS
DATAMODELUTILS_API MR::Expected<void> saveRevisionsSummarySync( const MR::ProgressCallback& progressCb = {} );
// The same for the single threaded build, which may not wait on its only thread: the json is written at once, its
// upload comes back in callbacks, and @p onDone gets the end on the main thread
DATAMODELUTILS_API void saveRevisionsSummaryAsync(
    std::function<void( const MR::Expected<void>& saved )> onDone, const MR::ProgressCallback& progressCb = {} );
// What approving or rejecting a revision ends in. It fails only when the summary is not saved: the summary holds the
// status of the revision. The approval status of the case is a result of its own and optional - the card of the case
// when the CMS took it, empty when it refused (logged) or was not asked
using RevisionStatusResult = MR::Expected<std::optional<WebServices::CaseDataResult>>;
using OnRevisionStatusSaved = std::function<void( const RevisionStatusResult& result )>;

// A worker, once the main thread has set the revision Approved and made it the main one: saves the summary, then tells
// the CMS the case is approved and writes the event to the history of the case, logged when it fails
DATAMODELUTILS_API RevisionStatusResult approveRevisionSync(
    const std::string& revisionName, const std::string& revisionUid, const MR::ProgressCallback& progressCb = {} );
// The same for the single threaded build: the summary and both requests come back in callbacks
DATAMODELUTILS_API void approveRevisionAsync(
    const std::string& revisionName, const std::string& revisionUid, OnRevisionStatusSaved onDone,
    const MR::ProgressCallback& progressCb = {} );
// A worker, once the main thread has set the revision Rejected: saves the summary, writes the event to the history,
// and resets the approval of the case when the revision was the approved one - the card comes back only then
DATAMODELUTILS_API RevisionStatusResult rejectRevisionSync(
    const std::string& revisionName, const std::string& revisionUid, const bool wasApproved, const std::string& comment,
    const MR::ProgressCallback& progressCb = {} );
DATAMODELUTILS_API void rejectRevisionAsync(
    const std::string& revisionName, const std::string& revisionUid, const bool wasApproved, const std::string& comment,
    OnRevisionStatusSaved onDone, const MR::ProgressCallback& progressCb = {} );
DATAMODELUTILS_API void importRevisionsSummary( const RevisionSummaryInfo& revisionsSummaryJson );
DATAMODELUTILS_API MR::Expected<std::vector<WebServices::CMSFileInfo>> collectRevisionsToMerge(
    const std::string& cloudId, const bool removeOldRevisions );
// The same without waiting, for the single threaded build, which opens a preview only: the older files of a revision
// are never deleted; @p onDone gets the revisions to merge on the main thread
DATAMODELUTILS_API void collectRevisionsToMergeAsync(
    const std::string& cloudId,
    std::function<void( const MR::Expected<std::vector<WebServices::CMSFileInfo>>& revisions )> onDone );
DATAMODELUTILS_API MR::Expected<RevisionSummaryInfo> getRevisionsSummaryJson(
    const std::string& cloudId, const std::filesystem::path& folder, const bool ignoreLock, const bool removeOldFiles );
// The same without waiting, for the single threaded build, which opens a preview only: the older summaries are never
// deleted, the file is downloaded into a folder of its own; @p onDone gets the summary on the main thread, empty when
// the case has none
DATAMODELUTILS_API void getRevisionsSummaryJsonAsync(
    const std::string& cloudId, const bool ignoreLock,
    std::function<void( const MR::Expected<RevisionSummaryInfo>& summary )> onDone );

// The revisions of a case of the CMS and the summary of their statuses, fetched ahead of its opening and only read:
// nothing is deleted on the server, the older files are listed for the opening that does
struct PrefetchedRevisions
{
    std::vector<WebServices::CMSFileInfo> toMerge; // the newest file of each revision, as collectRevisionsToMerge
    RevisionSummaryInfo summary; // empty when the case has none or it did not come
    // the files of toMerge that came; whether the case holds one already is known only once it is read
    std::vector<WebServices::CMSFileDownloadResult> downloaded;
    std::shared_ptr<MR::UniqueTemporaryFolder> folder; // holds them until they are merged
    std::vector<std::string> oldFiles; // older files of the revisions and of the summary
    bool summaryToFetch = false; // the case has a summary and it did not come: the opening fetches it
};
// What the opening of a case takes of its revisions, picked from one list of the files of the case, and the urls to
// download them by
struct RevisionsToFetch
{
    std::vector<WebServices::CMSFileInfo> toMerge; // the newest file of each revision, as collectRevisionsToMerge
    std::string summaryFile; // the latest, empty when the case has none
    std::string summaryUpdatedAt;
    std::vector<std::string> oldFiles; // older files of the revisions and of the summary
    std::vector<WebServices::S3FileDataResult> urls; // the summary first, then toMerge
};
// A worker: the list of the files of the case and one request of urls for the summary and the revisions to merge
DATAMODELUTILS_API MR::Expected<RevisionsToFetch> listRevisionsToFetchSync(
    const std::string& cloudId, const bool ignoreLock );
using OnRevisionsListed = std::function<void( const MR::Expected<RevisionsToFetch>& list )>;
// The same without waiting, for wasm: @p onDone on the main thread
DATAMODELUTILS_API void listRevisionsToFetchAsync(
    const std::string& cloudId, const bool ignoreLock, OnRevisionsListed onDone );
// What the downloads of @p list brought, in the order of its urls, into @p folder: the summary read, the revisions kept
// for the merge, which downloads those that did not come
DATAMODELUTILS_API PrefetchedRevisions prefetchedRevisions(
    const RevisionsToFetch& list, std::shared_ptr<MR::UniqueTemporaryFolder> folder,
    const std::vector<MR::Expected<WebServices::CMSFileDownloadResult>>& downloads );

} // namespace CaseManagement
