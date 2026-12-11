#pragma once
#include "exports.h"

#include "CaseManagementOpenCase.h"
#include "TaskWithOutcome.h"

#include <memory>
#include <string>
#include <vector>

// The file of a case of the CMS: CaseManagement::downloadCaseFileFromServer*
class TaskDownloadCaseFile : public TaskWithOutcome<CaseManagement::DownloadedCaseFile>
{
public:
    DATAMODELUTILS_API TaskDownloadCaseFile( std::string cloudId, const bool previewFile, const bool ignoreLock );

    DATAMODELUTILS_API virtual MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> run() override;
#ifdef __EMSCRIPTEN__
    // the file comes by callbacks, no worker waits for it
    virtual bool runsAsync() const override { return true; }
#endif
    DATAMODELUTILS_API virtual void runAsync( OnRun onDone ) override;
private:
    const std::string cloudId_;
    const bool previewFile_ = false;
    const bool ignoreLock_ = false;
};

// One file of a case by the url the server gave for it
class TaskDownloadByUrl : public TaskWithOutcome<WebServices::CMSFileDownloadResult>
{
public:
    DATAMODELUTILS_API TaskDownloadByUrl( WebServices::S3FileDataResult url, const std::filesystem::path& folder );

    DATAMODELUTILS_API virtual MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> run() override;
#ifdef __EMSCRIPTEN__
    // the file comes by callbacks, no worker waits for it
    virtual bool runsAsync() const override { return true; }
#endif
    DATAMODELUTILS_API virtual void runAsync( OnRun onDone ) override;
private:
    const WebServices::S3FileDataResult url_;
    WebServices::CMSFileDownloadResult result_; // where the file goes
};

// The revisions of a case being fetched: their list and urls, and a task of each file, queued as soon as the urls came
struct RevisionsBeingFetched
{
    CaseManagement::RevisionsToFetch list;
    std::shared_ptr<MR::UniqueTemporaryFolder> folder;
    std::vector<std::shared_ptr<TaskDownloadByUrl>> downloads; // in the order of list.urls
};

// The list of the revisions of a case of the CMS, the urls of their files - CaseManagement::listRevisionsToFetch* - and
// then the tasks that download them, left to TaskManager to run within its limits
class TaskListRevisions : public TaskWithOutcome<RevisionsBeingFetched>
{
public:
    DATAMODELUTILS_API TaskListRevisions( std::string cloudId, const bool ignoreLock );

    DATAMODELUTILS_API virtual MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> run() override;
#ifdef __EMSCRIPTEN__
    // the list and the urls come by callbacks, no worker waits for them
    virtual bool runsAsync() const override { return true; }
#endif
    DATAMODELUTILS_API virtual void runAsync( OnRun onDone ) override;
private:
    // the tasks of the files queued, or why there are none
    Outcome queueDownloads_( const MR::Expected<CaseManagement::RevisionsToFetch>& list ) const;

    const std::string cloudId_;
    const bool ignoreLock_ = false;
};

// What the opening of a case of the CMS takes from the server, fetched ahead of it by tasks of TaskManager - its file
// and its revisions - above the files of the configuration. The opening takes it from here instead of fetching again
class CasePrefetch : public std::enable_shared_from_this<CasePrefetch>
{
public:
    // queues the tasks; @p withRevisions is technical.OpenCase.MergeRevisions where the caller can read it - the viewer
    // starts at the token, before the configuration of the account has come, and fetches them whatever it says
    DATAMODELUTILS_API static std::shared_ptr<CasePrefetch> start(
        const std::string& cloudId, const bool previewFile, const bool ignoreLock, const bool withRevisions );

    const std::string& cloudId() const { return cloudId_; }

    // @p onDone gets what all the tasks brought, once they have ended, on the thread that ends the last - the main one
    // in wasm
    DATAMODELUTILS_API void whenDone( CaseManagement::OnCasePrefetched onDone ) const;
    // A worker: the same, waited for; a Cancel of the progress of the file stops all the tasks and ends at once, and so
    // does a file that did not come: nothing opens without it
    DATAMODELUTILS_API CaseManagement::PrefetchedCase wait() const;
    // A worker: the file alone waited for - the only part a Cancel stops
    DATAMODELUTILS_API void waitFile() const;
    // The tasks stopped: running ones end with an error, queued ones as soon as they start
    DATAMODELUTILS_API void stop() const;
    // The progress of the file, the longest to come; empty stops it
    DATAMODELUTILS_API void setProgressCallback( MR::ProgressCallback progressCb ) const;
private:
    CasePrefetch() = default;

    std::string cloudId_;
    std::shared_ptr<TaskDownloadCaseFile> file_;
    std::shared_ptr<TaskListRevisions> revisions_; // null without technical.OpenCase.MergeRevisions
};
