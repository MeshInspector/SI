#pragma once

#include "DataModel/SkullBoneDecimation.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRProgressCallback.h"

#include <boost/signals2/connection.hpp>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

namespace DMAPI
{
struct TaskStatusFull;
}

namespace Json
{
class Value;
}

namespace WebServices::CbctSegmentationWorkflow
{
struct Job;
}

// Manager for AI CBCT segmentation via workflow-jobs-service or the dentalmesh.ai service; owns the whole flow.
// State is kept only for the current session (nothing is persisted to the case data model).
class AICBCTSegmentationManager
{
public:
    static AICBCTSegmentationManager& instance();

    // Who segments: DentalMesh called directly, or our workflow-jobs-service that calls it and bills the case
    enum class Api
    {
        old,
        workflowService
    };
    // The api a new task goes to: the config's, unless the developer switched it for this session.
    Api api() const;
    void setApi( Api api ) { apiOverride_ = api; }

    // Return an empty string if the action is allowed, otherwise a human-readable reason to disable it.
    std::string submitDisableReason() const;
    std::string takeResultsDisableReason() const;

    // Submit the CBCT data to the AI service as a background TaskManager task.
    void submitTask();

    // Download the finished results and add them to the scene (foreground, with a progress bar).
    void takeResults();

    // Session state.
    bool hasSubmittedTask() const { return submittedTaskUID_.has_value(); }
    Api submittedTaskApi() const { return submittedTaskApi_; }
    const std::optional<std::string>& submittedTaskUID() const { return submittedTaskUID_; }
    const std::string& lastStatusStr() const { return lastStatusStr_; }

    // Developer-mode diagnostics.
    void checkToken();
    void queryActiveTasks();
    void getQueueLength();
    void deleteSubmittedTask();
    void checkCachePathAvailability();

    // Names of the pair of files that hold the prepared CBCT data on the CMS: the DICOM archive and the
    // sidecar with the voxel hash.
    struct PreparedCTDataNames
    {
        std::string zip;
        std::string sha256;
    };
    // The pair the CBCT of a case is prepared under for the service.
    static PreparedCTDataNames preparedCTDataNames( const std::string& caseCode );
    // The pair every case was prepared under before the names carried the case code.
    static const PreparedCTDataNames& legacyPreparedCTDataNames();
private:
    AICBCTSegmentationManager();

    friend class AISegmentationPollTask;

    // Stop the running poll task (if any) and clear session state; called when the case is closed.
    void stopTask_();
    // The poll task is pending, running or being canceled.
    bool isPollTaskRunning_() const;

    struct Params
    {
        Api api = Api::workflowService;
        std::filesystem::path resultsCacheFolder;
        int downloadTimeoutSeconds = 1800; // 30 min
        int downloadNoResponseTimeoutSeconds = 60; // a refused download is given up on long before downloadTimeout
        int pollStatusTimeGapSeconds = 10;
        int requestTimeoutSeconds = 60;
        int statusRequestTimeoutSeconds = 15;
        int requestAttemptCount = 3; // total attempts of a failing submit / status request, 1 disables retries
        int retryGapSeconds = 5;
        std::string environment; // "Prod" or "Test" (see DMAPI::Environment)
        std::string apiBaseUrl; // optional; overrides the environment's endpoint when non-empty
    };
    Params getParams_() const;
    // Apply the config to the DentalMesh API: environment, optional endpoint, timeouts; the key is asked anew
    void applyConfigToDMAPI_() const;
    // Local cache folder for downloaded results (may be empty => caching disabled). Initialized from config once.
    const std::filesystem::path& resultsCacheFolder_();

    // Prepared CBCT data uploaded to the CMS for the AI service.
    struct PreparedCTData
    {
        std::string ctDataUrl;
        std::string sha256Str;
        std::string zipPath; // the archive's path in the case
    };
    // Make sure the service holds a task with taskUid: charge meteredCaseId once and submit it when missing,
    // retrying while the server keeps failing. Returns the uid of the task, or a human-readable error.
    MR::Expected<std::string> ensureTaskSubmitted_(
        const PreparedCTData& preparedData, const Json::Value& metadataJson, const std::string& taskUid,
        const std::string& meteredCaseId, const std::function<bool()>& isCanceled );
    // The key both services find a segmentation by: the same voxels and metadata get the job already there.
    static std::string segmentationKey_( const std::string& voxelHash, const Json::Value& metadataJson );
    // Get the workflow job of segmentationKey that has not failed, created and started when the service holds none.
    MR::Expected<std::string> submitWorkflowJob_(
        const PreparedCTData& preparedData, const std::string& caseCode, const std::string& segmentationKey,
        const std::function<bool()>& isCanceled );
    // The referenceId of segmentationKey after failedJobCount failed jobs of it: the key itself, then a numbered
    // suffix.
    static std::string workflowReferenceId_( const std::string& segmentationKey, int failedJobCount );
    // Create the job of referenceId and start it if it is new, retrying while the server keeps failing.
    MR::Expected<WebServices::CbctSegmentationWorkflow::Job> createAndStartWorkflowJob_(
        const PreparedCTData& preparedData, const std::string& caseCode, const std::string& referenceId,
        const std::string& idempotencyKey, const std::function<bool()>& isCanceled );

    // Where a submitted task stands, said the same way for either api.
    struct ServerTaskState
    {
        std::string statusStr;
        bool succeeded = false;
        std::optional<std::string> failure;
    };
    MR::Expected<ServerTaskState> fetchServerTaskState_( Api api, const std::string& taskUid ) const;
    static ServerTaskState dentalMeshTaskState_( const DMAPI::TaskStatusFull& status );
    static MR::Expected<ServerTaskState> workflowJobState_( const WebServices::CbctSegmentationWorkflow::Job& job );

    // Look for the pair on the CMS and read its hash. With cleanupHalfPresent, a lone half of the pair is
    // deleted as a dubious state; without it, the lone half is left alone and the pair is reported missing.
    MR::Expected<PreparedCTData> checkExistsPreparedCBCTData_(
        const PreparedCTDataNames& names, bool cleanupHalfPresent, MR::ProgressCallback progressCallback );
    // Deletes the pair of the current case (never the legacy one).
    void silentDeletePreparedCBCTData_();
    MR::Expected<void> uploadPreparedData_( MR::ProgressCallback progressCallback );
    MR::Expected<PreparedCTData> uploadCheckPreparedCBCTData_( MR::ProgressCallback progressCallback );

    // Data extracted from a received results archive.
    struct LoadedData
    {
        std::map<int, std::shared_ptr<MR::Mesh>> teethMeshes;
        std::shared_ptr<MR::Mesh> mandible;
        std::shared_ptr<MR::Mesh> mandibleNerve;
        std::shared_ptr<MR::Mesh> maxilla;
        std::shared_ptr<MR::Mesh> airways;
    };
    MR::Expected<LoadedData> processReceivedMeshAIData_(
        const std::filesystem::path& receivedArchive, MR::ProgressCallback progressCallback = {} );
    // Boxes of the scene's teeth per jaw, in CBCT space, for the decimation; read on the main thread.
    std::map<JawType, MR::Box3f> liveTeethBoxesInCbct_() const;
    // Decimates the received bones of jaws that have teeth (technical.SkullBones.Decimation); runs off the main thread.
    void decimateLoadedBones_(
        LoadedData& loadedData, const std::map<JawType, MR::Box3f>& liveTeethBoxes,
        const DataModel::SkullBoneDecimationSettings& settings ) const;
    void addLoadedDataToScene_( const LoadedData& loadedData );

    // Why the results were not taken; stillRunning marks a server task that has not finished yet.
    struct TakeResultsError
    {
        std::string message;
        bool stillRunning = false;
        bool transient = false; // a failure another attempt with a fresh link may get past
    };
    static TakeResultsError statusRequestError_( const std::string& error );
    static TakeResultsError notSucceededError_( const ServerTaskState& state );
    static void showTakeResultsError_( const TakeResultsError& error );

    // Obtain the finished results: load them from the local cache, otherwise download and process them
    // from the service. Returns the loaded data or a human-readable error.
    MR::Expected<LoadedData, TakeResultsError> obtainResults_(
        Api api, const std::string& taskUid, const std::filesystem::path& cacheFolder, int downloadTimeoutSeconds,
        MR::ProgressCallback progress );
    // Download the archive, retrying a transient failure with a fresh link within downloadTimeoutSeconds.
    MR::Expected<void, TakeResultsError> downloadResultWithRetries_(
        Api api, const std::string& taskUid, const std::filesystem::path& outPath, int downloadTimeoutSeconds,
        MR::ProgressCallback progress );
    // One attempt: ask for the link, then download the archive through it.
    MR::Expected<void, TakeResultsError> downloadResultOnce_(
        Api api, const std::string& taskUid, const std::filesystem::path& outPath, int timeoutMs, int attempt,
        int attemptCount, MR::ProgressCallback progress );
    // The link to the result archive of a finished task; DentalMesh may give an empty one.
    MR::Expected<std::string, TakeResultsError> resultArchiveUrl_( Api api, const std::string& taskUid ) const;
    // Download the result archive to outPath via a link asked for right before.
    MR::Expected<void, TakeResultsError> downloadResultArchive_(
        const std::string& url, const std::filesystem::path& outPath, int timeoutMs, MR::ProgressCallback progress );

    // Marshalled to the main thread when called from a background task.
    void setSubmittedTaskUID_( std::string uid, Api api );
    void setLastStatusStr_( std::string status );

    // Session state (not persisted).
    std::optional<std::string> submittedTaskUID_;
    Api submittedTaskApi_ = Api::workflowService;
    std::optional<Api> apiOverride_;
    std::string lastStatusStr_;
    std::optional<int> pollTaskId_;
    std::filesystem::path resultsCacheFolder_cached_;
    bool resultsCacheFolderInitialized_ = false;

    boost::signals2::scoped_connection dataConnection_;
};
