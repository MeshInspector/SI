#include "AICBCTSegmentationManager.h"

#include "DentalMeshAPI.h"
#include "VoxelsHash.h"

#include "SmileInspectorPlugins/CTSegmentationPlugin.h"

#include "SmileInspectorCommonPlugins/UIShowModal.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/PermissionsUtils.h"
#include "DataModelUtils/TaskManager.h"
#include "DataModelUtils/WebServices/CbctSegmentationApiWorkflow.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"
#include "DataModelUtils/WebServices/WebRequestFuture.h"
#include "DataModelUtils/WebServices/WebSettings.h"
#include "DataModelUtils/WebServices/WindowsRootCertificates.h"

#include "DataModel/CTTooth.h"
#include "DataModel/Event.h"
#include "DataModel/SkullBone.h"
#include "DataModel/SkullBoneDecimation.h"
#include "DataModel/SkullVoxels.h"

#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRMesh/MRZip.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRWebRequest.h"
#include "MRVoxels/MRDicom.h"
#include "MRVoxels/MRVDBFloatGrid.h"

#include <fmt/ranges.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <regex>
#include <thread>

namespace
{

// The pair every case used to upload under one and the same name, so DentalMesh's billing list could not
// tell the cases apart. Existing cases still hold it on the CMS and keep using it: it is never deleted.
const AICBCTSegmentationManager::PreparedCTDataNames cLegacyPreparedCTDataNames{ "ct_data.zip", "ct_data.sha256.txt" };

// The service returns a failed job for its referenceId too, so after a failure the next numbered one is used
constexpr int cMaxFailedWorkflowJobsOfKey = 10;

AICBCTSegmentationManager::PreparedCTDataNames sPreparedCTDataNamesOfCase()
{
    return AICBCTSegmentationManager::preparedCTDataNames( DataModel::Case::instance().getCloudCMSId() );
}

void sSleepUnlessCanceled( int seconds, const std::function<bool()>& isCanceled )
{
    for ( int i = 0; i < seconds * 5 && !isCanceled(); ++i )
        std::this_thread::sleep_for( std::chrono::milliseconds( 200 ) );
}

bool sCanceledOrStopping()
{
    return MR::ProgressBar::isCanceled() || Threading::stopRequested();
}

int sMillisecondsLeft( std::chrono::steady_clock::time_point deadline )
{
    const auto millisecondsLeft =
        std::chrono::duration_cast<std::chrono::milliseconds>( deadline - std::chrono::steady_clock::now() ).count();
    return int( std::max<long long>( 0, millisecondsLeft ) );
}

bool sIsTransientDownloadFailure( const Json::Value& response )
{
    const int code = response["code"].asInt();
    // wasm puts the status text of any answer into "error", so a 4xx with an error is still an answer
    const bool transferBroke = code == 0 || ( !response["error"].asString().empty() && code < 400 );
    const bool serverMayRecover = code >= 500 || code == 403 || code == 408 || code == 429;
    // in wasm the fetch the wait gave up on goes on and would write the file of the next attempt
    return ( transferBroke || serverMayRecover ) && !response["requestStillRunning"].asBool();
}

// The server prefixes every file name with the task uid
std::string sToothPartName( const std::filesystem::path& path )
{
    const std::string fileName = MR::utf8string( path.filename() );
    const size_t toothPos = fileName.find( "tooth_" );
    return toothPos == std::string::npos ? fileName : fileName.substr( toothPos );
}

// A number given to several blobs comes as several files; Attach CT Roots picks the one at the crown
std::shared_ptr<MR::Mesh> sLoadToothParts(
    int fdi, const std::vector<std::filesystem::path>& partPaths, std::vector<std::string>& multiPartTeethReport )
{
    std::shared_ptr<MR::Mesh> toothMesh;
    std::vector<std::string> partNames;
    for ( const auto& path : partPaths )
    {
        auto loaded = MR::MeshLoad::fromAnySupportedFormat( path );
        if ( !loaded )
        {
            Logs::error( "AI CBCT results: {} not loaded: {}", sToothPartName( path ), loaded.error() );
            continue;
        }
        partNames.push_back( fmt::format( "{} ({:.0f} mm3)", sToothPartName( path ), loaded->volume() ) );
        if ( toothMesh )
            toothMesh->addMesh( *loaded );
        else
            toothMesh = std::make_shared<MR::Mesh>( std::move( loaded.value() ) );
    }
    if ( partNames.size() > 1 )
        multiPartTeethReport.push_back( fmt::format( "{}: {}", fdi, fmt::join( partNames, ", " ) ) );
    return toothMesh;
}

} // namespace

// Background task registered in the deferred TaskManager: uploads the CBCT data, submits the AI segmentation
// job and polls its status until the server is done. Its state is shown in the task-status ("green dot") panel.
class AISegmentationPollTask : public TaskManager::ITask
{
public:
    struct Result : public TaskManager::ITaskResult
    {};

    AICBCTSegmentationManager::Api api = AICBCTSegmentationManager::Api::workflowService;
    std::string caseCode; // CMS case the workflow job reads the archive from and writes the result to
    std::string meteredCaseId; // CMS case to bill once a new server task is submitted; empty = no billing

    virtual MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> run() override
    {
        auto& mgr = AICBCTSegmentationManager::instance();

        // The green-dot panel has no fine-grained progress, so the callback only watches for cancellation.
        MR::ProgressCallback cancelCb = [this]( float )
        {
            return !isCanceled();
        };
        std::function<bool()> canceled = [this]
        {
            return isCanceled();
        };

        // 1. upload / verify the CBCT data on the server
        mgr.setLastStatusStr_( _tr( "Uploading CBCT data" ) );
        auto prepared = mgr.uploadCheckPreparedCBCTData_( cancelCb );
        if ( !prepared )
            return MR::unexpected( fmt::format( f_tr( "Failed to upload CBCT data: {}" ), prepared.error() ) );
        if ( isCanceled() )
            return MR::unexpected( MR::stringOperationCanceled() );

        // 2. submit the task
        mgr.setLastStatusStr_( _tr( "Submitting" ) );
        DMAPI::MetadataParams metadataParams; // defaults so far
        const Json::Value metadataJson = DMAPI::metadataToJson( metadataParams );
        const std::string segmentationKey =
            AICBCTSegmentationManager::segmentationKey_( prepared.value().sha256Str, metadataJson );
        MR::Expected<std::string> submitted;
        if ( api == AICBCTSegmentationManager::Api::old )
            submitted =
                mgr.ensureTaskSubmitted_( prepared.value(), metadataJson, segmentationKey, meteredCaseId, canceled );
        else
            submitted = mgr.submitWorkflowJob_( prepared.value(), caseCode, segmentationKey, canceled );
        if ( !submitted )
            return MR::unexpected( submitted.error() );
        // the case may have closed meanwhile, and its task must not become the next case's one
        if ( isCanceled() )
            return MR::unexpected( MR::stringOperationCanceled() );
        const std::string taskUid = submitted.value();
        mgr.setSubmittedTaskUID_( taskUid, api );
        Logs::info( "AI CBCT segmentation task uid: {}", taskUid );

        // 3. poll status until the server finishes
        const AICBCTSegmentationManager::Params params = mgr.getParams_();
        const int pollGapSeconds = std::max( 1, params.pollStatusTimeGapSeconds );
        const int statusAttemptCount = std::max( 1, params.requestAttemptCount );
        int failedStatusAttempts = 0;
        for ( ;; )
        {
            if ( isCanceled() )
                return MR::unexpected( MR::stringOperationCanceled() );

            auto status = mgr.fetchServerTaskState_( api, taskUid );
            if ( !status )
            {
                // the job keeps running on the server, so a lost status request must not fail the task
                if ( ++failedStatusAttempts >= statusAttemptCount )
                    return MR::unexpected(
                        fmt::format(
                            f_tr(
                                "Lost the connection to the segmentation service: {}\n"
                                "The task keeps running on the server: take its results later with "
                                "Get AI CBCT Segmentation Results." ),
                            status.error() ) );
                Logs::error(
                    "AI CBCT segmentation status request failed ({}/{}): {}", failedStatusAttempts, statusAttemptCount,
                    status.error() );
                sSleepUnlessCanceled( std::max( 1, params.retryGapSeconds ), canceled );
                continue;
            }
            failedStatusAttempts = 0;

            const AICBCTSegmentationManager::ServerTaskState& s = status.value();
            mgr.setLastStatusStr_( s.statusStr );
            Logs::info( "AI CBCT segmentation status: {}", s.statusStr );

            if ( s.succeeded )
                return std::make_shared<Result>();
            if ( s.failure )
                return MR::unexpected( *s.failure );

            sSleepUnlessCanceled( pollGapSeconds, canceled );
        }
    }
};

AICBCTSegmentationManager::PreparedCTDataNames AICBCTSegmentationManager::preparedCTDataNames(
    const std::string& caseCode )
{
    // the case code in the name is what DentalMesh shows for the archive
    return { fmt::format( "ct_data_{}.zip", caseCode ), fmt::format( "ct_data_{}.sha256.txt", caseCode ) };
}

const AICBCTSegmentationManager::PreparedCTDataNames& AICBCTSegmentationManager::legacyPreparedCTDataNames()
{
    return cLegacyPreparedCTDataNames;
}

AICBCTSegmentationManager& AICBCTSegmentationManager::instance()
{
    static AICBCTSegmentationManager manager;
    return manager;
}

AICBCTSegmentationManager::AICBCTSegmentationManager()
{
    // A submitted poll task keeps polling the server for minutes; abort it when the case is closed
    // so it does not outlive the case it belongs to.
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::CaseClosed )
                stopTask_();
        } );
}

void AICBCTSegmentationManager::stopTask_()
{
    if ( pollTaskId_ )
    {
        TaskManager::instance().stopTask( *pollTaskId_ );
        TaskManager::instance().blockRunTask( *pollTaskId_ );
        pollTaskId_.reset();
    }
    submittedTaskUID_.reset();
    lastStatusStr_.clear();
}

AICBCTSegmentationManager::Params AICBCTSegmentationManager::getParams_() const
{
    // Read with the SAME type the plugin registers for this config path
    // (CTSegmentationPlugin::DentalMeshAIParams) - the config validator requires a single type per item.
    const auto cfg = MLHelpers::getConfig<
        CTSegmentationPlugin::DentalMeshAIParams,
        "technical.Plugins.CTSegmentationPlugin.CTSegmentationPluginParameters.DentalMeshAIParams">();

    Params p;
    p.api = cfg.api;
    p.resultsCacheFolder = MR::pathFromUtf8( cfg.resultsCacheFolder );
    p.downloadTimeoutSeconds = cfg.downloadTimeoutSeconds;
    p.downloadNoResponseTimeoutSeconds = cfg.downloadNoResponseTimeoutSeconds;
    p.pollStatusTimeGapSeconds = cfg.pollStatusTimeGapSeconds;
    p.requestTimeoutSeconds = cfg.requestTimeoutSeconds;
    p.statusRequestTimeoutSeconds = cfg.statusRequestTimeoutSeconds;
    p.requestAttemptCount = cfg.requestAttemptCount;
    p.retryGapSeconds = cfg.retryGapSeconds;
    p.environment = cfg.environment;
    p.apiBaseUrl = cfg.apiBaseUrl.value_or( std::string{} );
    return p;
}

AICBCTSegmentationManager::Api AICBCTSegmentationManager::api() const
{
    return apiOverride_ ? *apiOverride_ : getParams_().api;
}

void AICBCTSegmentationManager::applyConfigToDMAPI_() const
{
    const Params p = getParams_();
    DMAPI::setEnvironment(
        ( p.environment == "Test" || p.environment == "test" ) ? DMAPI::Environment::Test : DMAPI::Environment::Prod );
    DMAPI::setBaseUrl( p.apiBaseUrl );
    DMAPI::setRequestTimeoutSeconds( p.requestTimeoutSeconds );
    DMAPI::setStatusRequestTimeoutSeconds( p.statusRequestTimeoutSeconds );
}

MR::Expected<std::string> AICBCTSegmentationManager::ensureTaskSubmitted_(
    const PreparedCTData& preparedData, const Json::Value& metadataJson, const std::string& taskUid,
    const std::string& meteredCaseId, const std::function<bool()>& isCanceled )
{
    const Params params = getParams_();
    const int attemptCount = std::max( 1, params.requestAttemptCount );
    std::string firstSubmitError; // more actionable than a later failure of the existence check
    std::string lastError;
    bool chargeDue = !meteredCaseId.empty();

    // One existence check more than there are submits: the last one tells whether the final submit
    // reached the server even though its answer did not reach us.
    for ( int attempt = 1; attempt <= attemptCount + 1; ++attempt )
    {
        if ( isCanceled() )
            return MR::unexpected( MR::stringOperationCanceled() );

        // Only a definitive 404 means "not submitted yet"; on any other failure of this check retry it
        // instead of submitting, so a transient network error does not spawn a duplicate server job.
        auto existing = DMAPI::taskExists( taskUid );
        if ( existing && existing.value() )
            return taskUid;

        if ( attempt > attemptCount )
            break;

        if ( !existing )
        {
            lastError = fmt::format( f_tr( "Failed to check existing task: {}" ), existing.error() );
        }
        else
        {
            // an existing task is the service's cached result, so only a task submitted here is billed
            if ( chargeDue )
            {
                const auto charge =
                    WebServices::chargeMeteredAction( meteredCaseId, WebServices::MeteredAction::AI_CBCT_SEGMENTATION );
                if ( !charge )
                    return MR::unexpected( charge.error() );
                chargeDue = false;
            }

            auto submitted = DMAPI::submitCBCTTask( preparedData.ctDataUrl, preparedData.sha256Str, metadataJson );
            if ( submitted )
                return submitted.value();

            lastError = fmt::format( f_tr( "Failed to submit segmentation task: {}" ), submitted.error() );
            if ( firstSubmitError.empty() )
                firstSubmitError = lastError;
        }

        Logs::error( "AI CBCT segmentation submit attempt {}/{} failed: {}", attempt, attemptCount, lastError );
        sSleepUnlessCanceled( std::max( 1, params.retryGapSeconds ), isCanceled );
    }

    if ( !meteredCaseId.empty() && !chargeDue )
        Logs::warn(
            "AI CBCT segmentation was charged to case {}, but task {} was not submitted", meteredCaseId, taskUid );
    return MR::unexpected( firstSubmitError.empty() ? lastError : firstSubmitError );
}

MR::Expected<std::string> AICBCTSegmentationManager::submitWorkflowJob_(
    const PreparedCTData& preparedData, const std::string& caseCode, const std::string& segmentationKey,
    const std::function<bool()>& isCanceled )
{
    // One key for the retries of one create only: the service replays a key for a day, a failed job included
    const auto submitTimeMs =
        std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::system_clock::now().time_since_epoch() )
            .count();
    MR::Expected<std::string> submittedJobId = MR::unexpected(
        fmt::format( f_tr( "The segmentation of this CBCT has failed {} times" ), cMaxFailedWorkflowJobsOfKey ) );
    for ( int failedJobCount = 0; failedJobCount < cMaxFailedWorkflowJobsOfKey; ++failedJobCount )
    {
        const std::string referenceId = workflowReferenceId_( segmentationKey, failedJobCount );
        const std::string idempotencyKey =
            fmt::format( "{}-{}-{}", preparedData.sha256Str.substr( 0, 16 ), submitTimeMs, failedJobCount );
        auto job = createAndStartWorkflowJob_( preparedData, caseCode, referenceId, idempotencyKey, isCanceled );
        if ( !job )
        {
            submittedJobId = MR::unexpected( std::move( job.error() ) );
            break;
        }
        if ( job->status != "Failed" )
        {
            submittedJobId = job->id;
            break;
        }
        Logs::info(
            "AI CBCT segmentation: job {} of reference {} has failed, the next reference is tried", job->id,
            referenceId );
    }
    return submittedJobId;
}

std::string AICBCTSegmentationManager::segmentationKey_( const std::string& voxelHash, const Json::Value& metadataJson )
{
    // the uid DentalMesh keys its task by: the workflow jobs found by every earlier referenceId depend on it staying so
    return DMAPI::makeTaskUid( voxelHash, DMAPI::makeSHA256FromJson( metadataJson ) );
}

std::string AICBCTSegmentationManager::workflowReferenceId_( const std::string& segmentationKey, int failedJobCount )
{
    return failedJobCount == 0 ? segmentationKey : fmt::format( "{}-retry{}", segmentationKey, failedJobCount );
}

MR::Expected<WebServices::CbctSegmentationWorkflow::Job> AICBCTSegmentationManager::createAndStartWorkflowJob_(
    const PreparedCTData& preparedData, const std::string& caseCode, const std::string& referenceId,
    const std::string& idempotencyKey, const std::function<bool()>& isCanceled )
{
    namespace Workflow = WebServices::CbctSegmentationWorkflow;

    const Params params = getParams_();
    const int attemptCount = std::max( 1, params.requestAttemptCount );
    const int timeoutMs = 1000 * params.requestTimeoutSeconds;

    std::optional<std::string> jobId;
    std::optional<Workflow::Job> heldJob;
    std::string firstError;
    for ( int attempt = 1; attempt <= attemptCount; ++attempt )
    {
        if ( isCanceled() )
            return MR::unexpected( MR::stringOperationCanceled() );

        std::string error;
        if ( !jobId )
        {
            if ( auto created =
                     Workflow::createJob( caseCode, preparedData.zipPath, referenceId, idempotencyKey, timeoutMs ) )
                jobId = created.value();
            else
                error = created.error();
        }
        if ( jobId && !heldJob )
        {
            if ( auto job = Workflow::getJob( *jobId, timeoutMs ) )
                heldJob = std::move( job.value() );
            else
                error = job.error();
        }
        // a job the service already held for referenceId has been started once, whatever became of it
        if ( heldJob && heldJob->status != "Created" )
            return *heldJob;
        if ( heldJob )
        {
            if ( auto started = Workflow::startJob( heldJob->id, referenceId, timeoutMs ) )
            {
                heldJob->status = "Started";
                return *heldJob;
            }
            else
                error = started.error();
        }

        const std::string lastError = fmt::format( f_tr( "Failed to submit segmentation task: {}" ), error );
        if ( firstError.empty() )
            firstError = lastError;
        Logs::error( "AI CBCT segmentation submit attempt {}/{} failed: {}", attempt, attemptCount, lastError );
        if ( attempt < attemptCount )
            sSleepUnlessCanceled( std::max( 1, params.retryGapSeconds ), isCanceled );
    }
    return MR::unexpected( firstError );
}

MR::Expected<AICBCTSegmentationManager::ServerTaskState> AICBCTSegmentationManager::fetchServerTaskState_(
    Api api, const std::string& taskUid ) const
{
    if ( api == Api::old )
    {
        auto status = DMAPI::checkTaskStatus( taskUid );
        if ( !status )
            return MR::unexpected( status.error() );
        return dentalMeshTaskState_( status.value() );
    }

    auto job =
        WebServices::CbctSegmentationWorkflow::getJob( taskUid, 1000 * getParams_().statusRequestTimeoutSeconds );
    if ( !job )
        return MR::unexpected( job.error() );
    return workflowJobState_( job.value() );
}

AICBCTSegmentationManager::ServerTaskState AICBCTSegmentationManager::dentalMeshTaskState_(
    const DMAPI::TaskStatusFull& status )
{
    ServerTaskState state;
    state.statusStr =
        status.inference_progress.empty() ? status.status : ( status.status + " / " + status.inference_progress );
    state.succeeded = status.status == "success";
    if ( status.status == "failed" || status.status == "error" || status.status == "aborted" ||
         !status.error_description.empty() )
        state.failure = status.error_description.empty()
            ? fmt::format( f_tr( "Segmentation failed on server (status: {})" ), status.status )
            : status.error_description;
    return state;
}

MR::Expected<AICBCTSegmentationManager::ServerTaskState> AICBCTSegmentationManager::workflowJobState_(
    const WebServices::CbctSegmentationWorkflow::Job& job )
{
    if ( job.status != "Created" && job.status != "Started" && job.status != "Completed" && job.status != "Failed" )
    {
        Logs::error( "CBCT segmentation job {}: unknown status '{}'", job.id, job.status );
        return MR::unexpected( fmt::format( f_tr( "unknown status: {}" ), job.status ) );
    }
    ServerTaskState state;
    state.statusStr = job.status;
    state.succeeded = job.status == "Completed";
    if ( job.status == "Failed" )
        state.failure = job.error.empty()
            ? fmt::format( f_tr( "Segmentation failed on server (status: {})" ), job.status )
            : job.error;
    return state;
}

const std::filesystem::path& AICBCTSegmentationManager::resultsCacheFolder_()
{
    if ( !resultsCacheFolderInitialized_ )
    {
        resultsCacheFolder_cached_ = getParams_().resultsCacheFolder;
        if ( resultsCacheFolder_cached_.empty() )
        {
            // Portable default so the cache works out of the box on any OS
            // (the config value can be an OS-specific path that doesn't exist on this machine).
            std::error_code ec;
            if ( const auto tmp = std::filesystem::temp_directory_path( ec ); !ec )
                resultsCacheFolder_cached_ = tmp / "AICBCTCache";
        }
        if ( !resultsCacheFolder_cached_.empty() )
        {
            std::error_code ec;
            std::filesystem::create_directories( resultsCacheFolder_cached_, ec );
        }
        resultsCacheFolderInitialized_ = true;
    }
    return resultsCacheFolder_cached_;
}

void AICBCTSegmentationManager::setSubmittedTaskUID_( std::string uid, Api api )
{
    MR::CommandLoop::appendCommand(
        [this, uid = std::move( uid ), api]() mutable
        {
            submittedTaskUID_ = std::move( uid );
            submittedTaskApi_ = api;
            MR::Viewer::instanceRef().postEmptyEvent();
        } );
}

void AICBCTSegmentationManager::setLastStatusStr_( std::string status )
{
    MR::CommandLoop::appendCommand(
        [this, status = std::move( status )]() mutable
        {
            lastStatusStr_ = std::move( status );
            MR::Viewer::instanceRef().postEmptyEvent();
        } );
}

std::string AICBCTSegmentationManager::submitDisableReason() const
{
    if ( const auto checkPermissions = Permissions::checkPermission( "allow_ai_cbct_segmentation" ); !checkPermissions )
        return checkPermissions.error();

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return _tr( "No active case" );
    if ( const auto checkCBCT = DataModel::checkCBCTScanExists( jawPair ); !checkCBCT )
        return checkCBCT.error();

    if ( isPollTaskRunning_() )
        return _tr( "AI segmentation task is already running" );
    return {};
}

bool AICBCTSegmentationManager::isPollTaskRunning_() const
{
    if ( !pollTaskId_ )
        return false;
    const auto state = TaskManager::instance().getTaskState( pollTaskId_.value() );
    return state &&
        ( *state == TaskManager::TaskState::Pending || *state == TaskManager::TaskState::Running ||
          *state == TaskManager::TaskState::Canceling );
}

std::string AICBCTSegmentationManager::takeResultsDisableReason() const
{
    if ( const auto checkPermissions = Permissions::checkPermission( "allow_ai_cbct_segmentation" ); !checkPermissions )
        return checkPermissions.error();

    if ( isPollTaskRunning_() )
        return fmt::format( f_tr( "AI segmentation task is still running (status: {})" ), lastStatusStr_ );
    if ( !submittedTaskUID_.has_value() )
        return _tr( "No submitted AI segmentation task" );
    return {};
}

void AICBCTSegmentationManager::submitTask()
{
    if ( const std::string reason = submitDisableReason(); !reason.empty() )
    {
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Error,
              .name = s_tr( "Cannot start AI CBCT segmentation" ),
              .texts = { { reason } } } );
        return;
    }

    applyConfigToDMAPI_();

    auto task = std::make_shared<AISegmentationPollTask>();
    task->name = "AI CBCT Segmentation";
    task->api = api();
    task->caseCode = DataModel::Case::instance().getCloudCMSId();
    // workflow-jobs-service charges a job of its own once it completes
    if ( task->api == Api::old && DataModel::isCaseOpenedFromCMS() )
        task->meteredCaseId = DataModel::Case::instance().getCloudCMSId();
    task->countAttemptsAfterFail = 0; // do not automatically re-submit a failed server job
    task->onError = [this]( const std::string& error )
    {
        Logs::error( "AI CBCT segmentation task failed: {}", error );
        // Called on a worker thread => surface the reason on the main thread:
        // keep it in the status line and show an explicit error dialog (the task-status
        // "green dot" only conveys the red state, not the cause).
        MR::CommandLoop::appendCommand(
            [this, error]()
            {
                lastStatusStr_ = fmt::format( "{}: {}", _tr( "Failed" ), error );
                HelpersUI::ImGuiShowModalDialog(
                    { .dialogType = HelpersUI::ModalDialogType::Error,
                      .name = s_tr( "AI CBCT segmentation failed" ),
                      .texts = { { fmt::format( f_tr( "The AI CBCT segmentation task failed:\n{}" ), error ) } } } );
                MR::Viewer::instanceRef().postEmptyEvent();
            } );
    };

    lastStatusStr_ = _tr( "Submitting" );
    pollTaskId_ = TaskManager::instance().addTask( std::move( task ) );
}

void AICBCTSegmentationManager::takeResults()
{
    if ( const std::string reason = takeResultsDisableReason(); !reason.empty() )
    {
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Error,
              .name = s_tr( "Cannot take AI results" ),
              .texts = { { reason } } } );
        return;
    }

    applyConfigToDMAPI_();

    const std::string taskUid = submittedTaskUID_.value();
    const Api taskApi = submittedTaskApi_;
    const std::filesystem::path cacheFolder = resultsCacheFolder_();
    const int downloadTimeoutSeconds = getParams_().downloadTimeoutSeconds;

    Logs::info( "Call {}", "AICBCTSegmentationManager::takeResults()" );

    // read on the main thread: the worker gets the boxes, not the scene
    const auto boneDecimation = DataModel::loadSkullBoneDecimationSettings();
    const auto liveTeethBoxes = liveTeethBoxesInCbct_();

    int taskCount = 1;
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Taking AI results" ),
        [this, taskApi, taskUid, cacheFolder, downloadTimeoutSeconds, boneDecimation,
         liveTeethBoxes]() -> std::function<void()>
        {
            const auto progress = MR::ProgressBar::callBackSetProgress;
            auto results = obtainResults_( taskApi, taskUid, cacheFolder, downloadTimeoutSeconds, progress );
            if ( !results )
            {
                return [error = std::move( results.error() )]()
                {
                    showTakeResultsError_( error );
                };
            }
            decimateLoadedBones_( results.value(), liveTeethBoxes, boneDecimation );
            return [this, loadedData = std::move( results.value() )]()
            {
                addLoadedDataToScene_( loadedData );
                HelpersUI::ImGuiShowModalDialog(
                    { .dialogType = HelpersUI::ModalDialogType::Ok,
                      .name = s_tr( "Results loaded" ),
                      .texts = { { s_tr( "Segmentation results loaded successfully." ) } } } );
            };
        },
        taskCount );
}

void AICBCTSegmentationManager::showTakeResultsError_( const TakeResultsError& error )
{
    if ( error.message == MR::stringOperationCanceled() )
        return;
    if ( error.stillRunning )
        Logs::info( "AI CBCT results not taken: {}", error.message );
    else
        Logs::error( "AI CBCT results not taken: {}", error.message );
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = error.stillRunning ? HelpersUI::ModalDialogType::Info : HelpersUI::ModalDialogType::Error,
          .name = error.stillRunning ? s_tr( "AI results are not ready yet" ) : s_tr( "Failed to take AI results" ),
          .texts = { { error.message } } } );
}

MR::Expected<AICBCTSegmentationManager::LoadedData, AICBCTSegmentationManager::TakeResultsError>
AICBCTSegmentationManager::obtainResults_(
    Api api, const std::string& taskUid, const std::filesystem::path& cacheFolder, int downloadTimeoutSeconds,
    MR::ProgressCallback progress )
{
    // 1. Try the local cache first.
    if ( !cacheFolder.empty() )
    {
        std::error_code ec;
        const std::filesystem::path cachedResult = cacheFolder / ( taskUid + ".zip" );
        if ( std::filesystem::exists( cachedResult, ec ) )
        {
            MR::ProgressBar::forceSetTaskName( _tr( "Try load cached result" ) );
            if ( auto loaded = processReceivedMeshAIData_( cachedResult ) )
                return std::move( loaded.value() );
        }
    }

    MR::reportProgress( progress, 0.1f );

    // 2. Otherwise query the service and download the finished archive.
    const auto tmpFolder = MR::UniqueTemporaryFolder();
    const std::filesystem::path resultFileName = taskUid + ".zip";
    const std::filesystem::path resultPath = tmpFolder / resultFileName;
    if ( auto downloaded = downloadResultWithRetries_( api, taskUid, resultPath, downloadTimeoutSeconds, progress );
         !downloaded )
        return MR::unexpected( downloaded.error() );

    // Cache the freshly downloaded archive for next time.
    if ( !cacheFolder.empty() )
    {
        std::error_code ec;
        std::filesystem::copy(
            resultPath, cacheFolder / resultFileName, std::filesystem::copy_options::overwrite_existing, ec );
        if ( ec )
            Logs::error( "Error {}", ec.message() );
    }

    MR::reportProgress( progress, 0.8f );
    auto loaded = processReceivedMeshAIData_( resultPath );
    if ( !loaded )
        return MR::unexpected(
            TakeResultsError{
                .message = fmt::format( f_tr( "Error processing received data: {}" ), loaded.error() ) } );
    return std::move( loaded.value() );
}

MR::Expected<void, AICBCTSegmentationManager::TakeResultsError> AICBCTSegmentationManager::downloadResultWithRetries_(
    Api api, const std::string& taskUid, const std::filesystem::path& outPath, int downloadTimeoutSeconds,
    MR::ProgressCallback progress )
{
    const Params params = getParams_();
    const int attemptCount = std::max( 1, params.requestAttemptCount );
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( downloadTimeoutSeconds );

    MR::Expected<void, TakeResultsError> downloaded;
    for ( int attempt = 1; attempt <= attemptCount; ++attempt )
    {
        downloaded = downloadResultOnce_(
            api, taskUid, outPath, sMillisecondsLeft( deadline ), attempt, attemptCount, progress );
        const int retryGapSeconds = std::max( 1, params.retryGapSeconds );
        // no attempt is started with less time left than the no-response cap
        const bool timeLeftForAttempt =
            sMillisecondsLeft( deadline ) - 1000 * retryGapSeconds >= 1000 * params.downloadNoResponseTimeoutSeconds;
        if ( downloaded || !downloaded.error().transient || attempt == attemptCount || !timeLeftForAttempt )
            break;
        Logs::warn(
            "AI CBCT results: attempt {}/{} failed, trying again: {}", attempt, attemptCount,
            downloaded.error().message );
        sSleepUnlessCanceled( retryGapSeconds, sCanceledOrStopping );
        if ( sCanceledOrStopping() )
        {
            downloaded = MR::unexpected( TakeResultsError{ .message = MR::stringOperationCanceled() } );
            break;
        }
    }
    return downloaded;
}

MR::Expected<void, AICBCTSegmentationManager::TakeResultsError> AICBCTSegmentationManager::downloadResultOnce_(
    Api api, const std::string& taskUid, const std::filesystem::path& outPath, int timeoutMs, int attempt,
    int attemptCount, MR::ProgressCallback progress )
{
    MR::ProgressBar::forceSetTaskName( _tr( "Requesting the download link" ) );
    auto resultUrl = resultArchiveUrl_( api, taskUid );
    if ( !resultUrl )
        return MR::unexpected( resultUrl.error() );

    MR::reportProgress( progress, 0.2f );
    MR::ProgressBar::forceSetTaskName(
        attempt == 1 ? _tr( "Downloading" )
                     : fmt::format( f_tr( "Downloading, attempt {} of {}" ), attempt, attemptCount ) );
    return downloadResultArchive_( resultUrl.value(), outPath, timeoutMs, progress );
}

MR::Expected<std::string, AICBCTSegmentationManager::TakeResultsError> AICBCTSegmentationManager::resultArchiveUrl_(
    Api api, const std::string& taskUid ) const
{
    if ( api == Api::old )
    {
        auto status = DMAPI::checkTaskStatus( taskUid );
        if ( !status )
            return MR::unexpected( statusRequestError_( status.error() ) );
        if ( const ServerTaskState state = dentalMeshTaskState_( status.value() ); !state.succeeded )
            return MR::unexpected( notSucceededError_( state ) );
        // Per agreement with DentalMesh the short link (stl_url) is the only one used: it is regenerated on access.
        return status.value().stl_url;
    }

    auto job = WebServices::CbctSegmentationWorkflow::getJob( taskUid, 1000 * getParams_().requestTimeoutSeconds );
    if ( !job )
        return MR::unexpected( statusRequestError_( job.error() ) );
    const auto state = workflowJobState_( job.value() );
    if ( !state )
        return MR::unexpected(
            TakeResultsError{ .message = fmt::format( f_tr( "Failed to get task status: {}" ), state.error() ) } );
    if ( !state->succeeded )
        return MR::unexpected( notSucceededError_( state.value() ) );
    // the service copies DentalMesh's STL archive as it is, named "stl" plus the extension DentalMesh sent it with
    std::vector<std::string> outputNames;
    for ( const auto& file : job->output )
    {
        if ( std::filesystem::path( file.name ).stem() == "stl" )
            return file.downloadUrl;
        outputNames.push_back( file.name );
    }
    Logs::error( "AI CBCT segmentation job {} has no stl output: [{}]", taskUid, fmt::join( outputNames, ", " ) );
    return MR::unexpected(
        TakeResultsError{
            .message = fmt::format(
                f_tr( "The segmentation finished without the STL archive. The service returned: {}" ),
                outputNames.empty() ? std::string( "-" ) : fmt::format( "{}", fmt::join( outputNames, ", " ) ) ) } );
}

AICBCTSegmentationManager::TakeResultsError AICBCTSegmentationManager::statusRequestError_( const std::string& error )
{
    return { .message = fmt::format( f_tr( "Failed to get task status: {}" ), error ), .transient = true };
}

AICBCTSegmentationManager::TakeResultsError AICBCTSegmentationManager::notSucceededError_(
    const ServerTaskState& state )
{
    if ( state.failure )
        return { .message = *state.failure };
    return {
        .message = fmt::format(
            f_tr(
                "The AI segmentation task is still running on the server (status: {}). "
                "Try again in a few minutes." ),
            state.statusStr ),
        .stillRunning = true };
}

MR::Expected<void, AICBCTSegmentationManager::TakeResultsError> AICBCTSegmentationManager::downloadResultArchive_(
    const std::string& url, const std::filesystem::path& outPath, int timeoutMs, MR::ProgressCallback progress )
{
    if ( url.empty() )
        return MR::unexpected(
            TakeResultsError{ .message = s_tr( "The service did not return a download link for the results." ) } );

    WebServices::fetchMissingWindowsRootCertificate( url );
    MR::WebRequest req( url );
    req.setMethod( MR::WebRequest::Method::Get );
    req.setOutputPath( outPath );
    Json::Value resp = WebServices::sendRequestAndWait(
        std::move( req ),
        { .timeoutMs = timeoutMs,
          .noResponseTimeoutMs = 1000 * getParams_().downloadNoResponseTimeoutSeconds,
          .downloadProgress = MR::subprogress( progress, 0.2f, 0.5f ),
          .isCanceled = sCanceledOrStopping } );
    Logs::Sensitive::info( "Download response: {}", resp.toStyledString() );

    MR::reportProgress( progress, 0.5f );

    // a canceled download is not a broken link: report it as it is, without the advice below
    if ( sCanceledOrStopping() )
        return MR::unexpected( TakeResultsError{ .message = MR::stringOperationCanceled() } );

    if ( auto res = WebServices::parseResponseWithRequiredCode( resp, 200 ); !res )
        return MR::unexpected(
            TakeResultsError{
                .message = fmt::format(
                    f_tr(
                        "Failed to download the segmentation results: {}.\n"
                        "Check the internet connection and run Get AI CBCT Segmentation Results again." ),
                    res.error() ),
                .transient = sIsTransientDownloadFailure( resp ) } );
    return {};
}

MR::Expected<AICBCTSegmentationManager::PreparedCTData> AICBCTSegmentationManager::checkExistsPreparedCBCTData_(
    const PreparedCTDataNames& names, bool cleanupHalfPresent, MR::ProgressCallback progressCallback )
{
    std::string error;
    const auto cloudId = DataModel::Case::instance().getCloudCMSId();

    std::vector<WebServices::S3FileDataResult> taskFiles;
    const std::vector<std::string> filePathsOnServer = { names.zip, names.sha256 };
    if ( auto maybeRequiredFilesData = WebServices::getFilesDataFromServer( cloudId, filePathsOnServer, true ) )
    {
        taskFiles = maybeRequiredFilesData.value();
    }
    else
    {
        return MR::unexpected( maybeRequiredFilesData.error() );
    }

    if ( !MR::reportProgress( progressCallback, 0.2f ) )
    {
        return MR::unexpected( MR::stringOperationCanceled() );
    }

    std::string ctDataURL;
    std::string sha256Str;
    for ( const WebServices::S3FileDataResult& fileInfo : taskFiles )
    {
        if ( fileInfo.filePath == names.zip )
        {
            ctDataURL = fileInfo.url;
        }
        else if ( fileInfo.filePath == names.sha256 )
        {
            const auto tmpFolder = MR::UniqueTemporaryFolder();
            if ( MR::Expected<WebServices::CMSFileDownloadResult> downloadResult =
                     WebServices::downloadFileFromServerByUidSync( cloudId, tmpFolder, fileInfo.uid, true ) )
            {
                std::ifstream in( downloadResult.value().path, std::ios::in );
                std::getline( in, sha256Str );
                in.close();
            }
            else
            {
                error = downloadResult.error();
            }
        }
    }

    if ( !MR::reportProgress( progressCallback, 0.3f ) )
    {
        return MR::unexpected( MR::stringOperationCanceled() );
    }

    const bool urlAvailable = !ctDataURL.empty();
    const bool sha256StrAvailable = !sha256Str.empty();

    if ( cleanupHalfPresent && ( !urlAvailable || !sha256StrAvailable ) )
    {
        std::vector<std::string> filesToDelete;
        // That is incorrect state, just delete all data
        if ( !urlAvailable )
        {
            // have sha256 but no CT
            filesToDelete.emplace_back( names.sha256 );
        }
        if ( !sha256StrAvailable )
        {
            // have CT but no sha256
            filesToDelete.emplace_back( names.zip );
        }

        if ( auto mayBeDeleted = WebServices::deleteFilesOnServer( cloudId, filesToDelete ); !mayBeDeleted )
        {
            return MR::unexpected(
                fmt::format( "Error trying to erase dubious prepared CT data {}", mayBeDeleted.error() ) );
        }
    }

    if ( !MR::reportProgress( progressCallback, 0.3f ) )
    {
        return MR::unexpected( MR::stringOperationCanceled() );
    }

    if ( urlAvailable && sha256StrAvailable )
    {
        // Ok, data for service exists and correct
        return PreparedCTData{ ctDataURL, sha256Str, names.zip };
    }

    return MR::unexpected( "No required data" );
}

void AICBCTSegmentationManager::silentDeletePreparedCBCTData_()
{
    const auto cloudId = DataModel::Case::instance().getCloudCMSId();

    const PreparedCTDataNames names = sPreparedCTDataNamesOfCase();
    const std::vector<std::string> filePathsOnServer = { names.zip, names.sha256 };
    if ( auto mayBeDeleted = WebServices::deleteFilesOnServer( cloudId, filePathsOnServer ); !mayBeDeleted )
    {
        // Deletion of non existing file also probably is error
        Logs::error( "{}", mayBeDeleted.error() );
    }
}

MR::Expected<void> AICBCTSegmentationManager::uploadPreparedData_( MR::ProgressCallback progressCallback )
{
    MR::reportProgress( progressCallback, 0.f );
    Logs::info( "AI CBCT: {}", "Dumping CBCT data" );

    const auto jawPair = DataModel::getActiveJawPair();
    if ( const auto checkCBCTScanExists = DataModel::checkCBCTScanExists( jawPair ); !checkCBCTScanExists )
        return MR::unexpected( checkCBCTScanExists.error() );

    const auto cbct = DataModel::getCBCT( jawPair );
    const MR::VdbVolume& volume = cbct->varVdbVolume();

    const auto tmpFolder = MR::UniqueTemporaryFolder();
    std::error_code ec;
    std::filesystem::path ct_folder = tmpFolder / std::filesystem::path( "ct_data" );

    std::filesystem::create_directory( ct_folder, ec );
    std::filesystem::path saveFilePath = ct_folder / "saved.dcm";

    {
        // On load we change units from meters to millimeters; for saving we must use meters.
        // Operate on a copy (shares the underlying grid, owns its voxelSize) so this background
        // task never mutates the shared scene volume that the render thread may read concurrently.
        MR::VdbVolume volumeInMeters = volume;
        volumeInMeters.voxelSize /= 1000.f;
        std::ignore =
            MR::VoxelsSave::toDicom( volumeInMeters, saveFilePath, MR::subprogress( progressCallback, 0.1f, 0.2f ) );
    }

    MR::reportProgress( progressCallback, 0.1f );
    Logs::info( "AI CBCT: {}", "Zipping CBCT data" );

    // the local file names become the paths on the server
    const PreparedCTDataNames names = sPreparedCTDataNamesOfCase();
    std::filesystem::path archivePath = tmpFolder / std::filesystem::path( names.zip );
    std::filesystem::path sha256Path =
        tmpFolder / std::filesystem::path( names.sha256 ); // keep data in a file to avoid long names

    MR::CompressZipSettings compressSettings;
    compressSettings.cb = MR::subprogress( progressCallback, 0.1f, 0.5f );
    auto compressed = MR::compressZip( archivePath, ct_folder, compressSettings );

    if ( !compressed.has_value() )
    {
        return MR::unexpected( compressed.error() );
    }

    MR::reportProgress( progressCallback, 0.5f );

    Logs::info( "AI CBCT: {}", "Calculating hash" );

    if ( auto mayBeHash = calculateVoxelsHash( volume ) )
    {
        const std::string& sha256Str = mayBeHash.value();
        std::ofstream ofs( sha256Path, std::ios::out );
        ofs << sha256Str << std::endl;
        ofs.flush();
        ofs.close();
    }
    else
    {
        return MR::unexpected( mayBeHash.error() );
    }

    MR::reportProgress( progressCallback, 0.6f );
    Logs::info( "AI CBCT: {}", "Upload data for service" );

    const auto cloudId = DataModel::Case::instance().getCloudCMSId();
    const auto resSha256 = WebServices::uploadFileToServerSync(
        cloudId, sha256Path, true, MR::subprogress( progressCallback, 0.6f, 0.7f ) );
    if ( !resSha256 )
    {
        return MR::unexpected( resSha256.error() );
    }

    MR::reportProgress( progressCallback, 0.7f );
    const auto res = WebServices::uploadFileToServerSync(
        cloudId, archivePath, true, MR::subprogress( progressCallback, 0.7f, 0.9f ) );

    MR::reportProgress( progressCallback, 0.95f );
    WebServices::CMSFile cmsFile;
    if ( res )
    {
        return MR::Expected<void>();
    }
    else
    {
        return MR::unexpected( res.error() );
    }
}

MR::Expected<AICBCTSegmentationManager::PreparedCTData> AICBCTSegmentationManager::uploadCheckPreparedCBCTData_(
    MR::ProgressCallback progressCallback )
{
    const PreparedCTDataNames names = sPreparedCTDataNamesOfCase();

    // 1. the pair of this case
    if ( MR::Expected<PreparedCTData> prepared =
             checkExistsPreparedCBCTData_( names, true, MR::subprogress( progressCallback, 0.f, 0.05f ) );
         prepared.has_value() )
    {
        Logs::info( "AI CBCT: using the prepared CBCT data of this case: {}", names.zip );
        if ( !MR::reportProgress( progressCallback, 1.f ) )
        {
            return MR::unexpected( MR::stringOperationCanceled() );
        }
        return prepared;
    }
    if ( !MR::reportProgress( progressCallback, 0.05f ) )
    {
        return MR::unexpected( MR::stringOperationCanceled() );
    }

    // 2. the legacy pair of a case prepared before the names carried the case code: it is reused as it is,
    // since the service task is keyed by the hash, not by the name - and a lone half of it is left alone
    if ( MR::Expected<PreparedCTData> prepared = checkExistsPreparedCBCTData_(
             cLegacyPreparedCTDataNames, false, MR::subprogress( progressCallback, 0.05f, 0.1f ) );
         prepared.has_value() )
    {
        Logs::info( "AI CBCT: using the legacy prepared CBCT data: {}", cLegacyPreparedCTDataNames.zip );
        if ( !MR::reportProgress( progressCallback, 1.f ) )
        {
            return MR::unexpected( MR::stringOperationCanceled() );
        }
        return prepared;
    }

    // 3. neither: upload under the names of this case
    MR::reportProgress( progressCallback, 0.1f );
    silentDeletePreparedCBCTData_();
    MR::reportProgress( progressCallback, 0.2f );

    if ( auto maybeUploaded = uploadPreparedData_( MR::subprogress( progressCallback, 0.2f, 0.9f ) );
         maybeUploaded.has_value() )
    {
        // Downloading data from server to make sure it is fine (delay should be small anyway)
        return checkExistsPreparedCBCTData_( names, true, MR::subprogress( progressCallback, 0.9f, 1.f ) );
    }
    else
    {
        return MR::unexpected( maybeUploaded.error() );
    }
}

MR::Expected<AICBCTSegmentationManager::LoadedData> AICBCTSegmentationManager::processReceivedMeshAIData_(
    const std::filesystem::path& receivedArchive, MR::ProgressCallback /* progressCallback */ /*= {} */ )
{
    const auto tmpFolder = MR::UniqueTemporaryFolder();
    if ( auto mayBeDecompressed = MR::decompressZip( receivedArchive, tmpFolder ) )
    {
        std::map<int, std::vector<std::filesystem::path>> segmentedTeethPaths;
        std::optional<std::filesystem::path> mayBeMandiblePath;
        std::optional<std::filesystem::path> mayBeMandibleNervePath;
        std::optional<std::filesystem::path> mayBeMaxillaPath;
        std::optional<std::filesystem::path> mayBeAirwaysPath;

        const std::regex regExpTeeth( "tooth_([1-4]{1})([1-8]{1})" );
        for ( const auto& entry : std::filesystem::directory_iterator( tmpFolder ) )
        {
            if ( !entry.is_directory() )
            {
                const std::filesystem::path file = entry.path();
                std::string baseName = MR::utf8string( file.stem() );
                std::smatch match;
                if ( std::regex_search( baseName, match, regExpTeeth ) )
                {
                    const char digit1 = match[1].str()[0];
                    const char digit2 = match[2].str()[0];
                    int fdi = ( digit1 - '0' ) * 10 + ( digit2 - '0' );
                    segmentedTeethPaths[fdi].push_back( file );
                }
                else if ( baseName.find( "mandible_nerve" ) != std::string::npos ) // nerve must before simply mandible
                {
                    mayBeMandibleNervePath = file;
                }
                else if ( baseName.find( "mandible" ) != std::string::npos )
                {
                    mayBeMandiblePath = file;
                }
                else if ( baseName.find( "maxilla" ) != std::string::npos )
                {
                    mayBeMaxillaPath = file;
                }
                else if ( baseName.find( "airways" ) != std::string::npos )
                {
                    mayBeAirwaysPath = file;
                }
            }
        }

        LoadedData loadedData;

        // Files have been extracted a moment ago and not too big for modern computers.
        // Thus we can expect they are cached in memory.
        // That make big sense of parallel loading
        std::vector<int> loadedFdis, failedFdis;
        std::vector<std::string> multiPartTeethReport;
        for ( auto& [fdi, partPaths] : segmentedTeethPaths )
        {
            std::ranges::sort( partPaths ); // keeps the merged mesh the same on every file system
            if ( auto mesh = sLoadToothParts( fdi, partPaths, multiPartTeethReport ) )
            {
                loadedData.teethMeshes.emplace( fdi, std::move( mesh ) );
                loadedFdis.push_back( fdi );
            }
            else
            {
                failedFdis.push_back( fdi );
            }
        }

        Logs::info(
            "AI CBCT results: teeth [{}]; failed to load [{}]; teeth of several parts [{}]",
            fmt::join( loadedFdis, ", " ), fmt::join( failedFdis, ", " ), fmt::join( multiPartTeethReport, "; " ) );

        if ( mayBeMandiblePath )
        {
            if ( auto loaded = MR::MeshLoad::fromAnySupportedFormat( mayBeMandiblePath.value() ); loaded.has_value() )
            {
                loadedData.mandible = std::make_shared<MR::Mesh>( std::move( loaded.value() ) );
            }
        }

        if ( mayBeMandibleNervePath )
        {
            if ( auto loaded = MR::MeshLoad::fromAnySupportedFormat( mayBeMandibleNervePath.value() );
                 loaded.has_value() )
            {
                loadedData.mandibleNerve = std::make_shared<MR::Mesh>( std::move( loaded.value() ) );
            }
        }

        if ( mayBeMaxillaPath )
        {
            if ( auto loaded = MR::MeshLoad::fromAnySupportedFormat( mayBeMaxillaPath.value() ); loaded.has_value() )
            {
                loadedData.maxilla = std::make_shared<MR::Mesh>( std::move( loaded.value() ) );
            }
        }

        if ( mayBeAirwaysPath )
        {
            if ( auto loaded = MR::MeshLoad::fromAnySupportedFormat( mayBeAirwaysPath.value() ); loaded.has_value() )
            {
                loadedData.airways = std::make_shared<MR::Mesh>( std::move( loaded.value() ) );
            }
        }

        return loadedData;
    }
    else
    {
        return MR::unexpected( mayBeDecompressed.error() );
    }
}

std::map<JawType, MR::Box3f> AICBCTSegmentationManager::liveTeethBoxesInCbct_() const
{
    std::map<JawType, MR::Box3f> teethBoxes;
    const auto& jawPair = DataModel::getActiveJawPair();
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        // the received meshes are in CBCT space, which addLoadedDataToScene_ leaves by the inverse of this transform
        if ( const auto teethBox =
                 DataModel::teethBoxInBoneMesh( jawPair, jawType, DataModel::getXfToCbctForJaw( jawType ) ) )
            teethBoxes[jawType] = *teethBox;
    }
    return teethBoxes;
}

void AICBCTSegmentationManager::decimateLoadedBones_(
    LoadedData& loadedData, const std::map<JawType, MR::Box3f>& liveTeethBoxes,
    const DataModel::SkullBoneDecimationSettings& settings ) const
{
    if ( !settings.OnAICBCT )
        return;
    for ( const auto& [jawType, boneMesh] :
          { std::pair{ JawType::Upper, &loadedData.maxilla }, std::pair{ JawType::Lower, &loadedData.mandible } } )
    {
        if ( !*boneMesh || !DataModel::skullBoneNeedsDecimation( **boneMesh, settings ) )
            continue;
        // the scene's teeth are crowns until the roots are attached; the received CT teeth carry the roots
        MR::Box3f teethBox;
        if ( const auto liveBox = liveTeethBoxes.find( jawType ); liveBox != liveTeethBoxes.end() )
            teethBox = liveBox->second;
        for ( const auto& [fdi, toothMesh] : loadedData.teethMeshes )
            if ( toothMesh && ToothID::fromFdi( fdi ).jawType() == jawType )
                teethBox.include( toothMesh->computeBoundingBox() );
        if ( !teethBox.valid() )
        {
            Logs::info( "Bone decimation jaw {}: skipped, the jaw has no teeth", int( jawType ) );
            continue;
        }
        if ( auto decimatedMesh = DataModel::decimateSkullBoneMesh( **boneMesh, jawType, teethBox, settings ) )
            *boneMesh = std::move( decimatedMesh );
    }
}

void AICBCTSegmentationManager::addLoadedDataToScene_( const AICBCTSegmentationManager::LoadedData& loadedData )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    std::map<JawType, MR::AffineXf3f> xfs;

    for ( auto jawType : { JawType::Upper, JawType::Lower } )
        xfs[jawType] = DataModel::getXfToCbctForJaw( jawType ).inverse();

    std::vector<int> addedFdis;
    for ( auto [fdi, mesh] : loadedData.teethMeshes )
    {
        ToothID id = ToothID::fromFdi( fdi );
        mesh->transform( xfs.at( id.jawType() ) );

        std::shared_ptr<DataModel::CTTooth> ctTooth = std::make_shared<DataModel::CTTooth>();
        ctTooth->setMesh( std::move( mesh ) );
        ctTooth->setToothID( ToothID::fromFdi( fdi ) );
        ctTooth->setOrigin( DataModel::CTToothOrigin::AI );
        DataModel::addCTTooth( jawPair, ctTooth );
        addedFdis.push_back( fdi );
    }

    Logs::info( "AI CBCT: CT teeth added to the scene [{}]", fmt::join( addedFdis, ", " ) );

    if ( loadedData.maxilla )
    {
        loadedData.maxilla->transform( xfs.at( JawType::Upper ) );
        std::shared_ptr<DataModel::SkullBone> bone = std::make_shared<DataModel::SkullBone>();
        bone->setMesh( loadedData.maxilla );

        DataModel::addSkullBone( jawPair, JawType::Upper, bone );
    }

    if ( loadedData.mandible )
    {
        loadedData.mandible->transform( xfs.at( JawType::Lower ) );
        std::shared_ptr<DataModel::SkullBone> bone = std::make_shared<DataModel::SkullBone>();
        bone->setMesh( loadedData.mandible );

        DataModel::addSkullBone( jawPair, JawType::Lower, bone );
    }

    // the roots are overlaid on the standard view; the skull bones stay hidden, they would cover them
    if ( !loadedData.teethMeshes.empty() )
    {
        Visibility::setJawsVisible( true, jawPair ); // the CT teeth trees are their children
        Visibility::setCTTeethTreesVisible( true, jawPair );
        Visibility::setGingivaScansVisible( false, jawPair );
        Visibility::setGingivasVisible( false, jawPair );
    }
}

void AICBCTSegmentationManager::checkToken()
{
    applyConfigToDMAPI_();
    if ( auto mayBeTokenStatus = DMAPI::authTokenCheck() )
    {
        const bool status = mayBeTokenStatus.value();
        const std::string statusStr = status ? _tr( "Authorized" ) : _tr( "Not authorized" );
        Logs::info( "Authorization status: {}", statusStr );
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Ok,
              .name = s_tr( "Authorization status" ),
              .texts = { { fmt::format( f_tr( "Authorization status: {}" ), statusStr ) } } } );
    }
    else
    {
        Logs::error( "Error active tasks: {}", mayBeTokenStatus.error() );

        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Error,
              .name = s_tr( "Token check failed" ),
              .texts = { { fmt::format( f_tr( "Authorization check error: {}" ), mayBeTokenStatus.error() ) } } } );
    }
}

void AICBCTSegmentationManager::queryActiveTasks()
{
    applyConfigToDMAPI_();
    if ( auto mayBeTasks = DMAPI::queryActiveTasks() )
    {
        auto& tasks = mayBeTasks.value();
        std::cout << "Active tasks (total " << tasks.size() << "):" << std::endl;
        for ( auto& [name, statusStr] : tasks )
        {
            std::cout << name << " : " << statusStr << std::endl;
        }
    }
    else
    {
        Logs::error( "Error active tasks: {}", mayBeTasks.error() );
    }
}

void AICBCTSegmentationManager::getQueueLength()
{
    applyConfigToDMAPI_();
    if ( auto mayBeQueueLength = DMAPI::getQueueLength() )
    {
        auto& length = mayBeQueueLength.value();
        std::cout << "Queue length:" << length << std::endl;
    }
    else
    {
        Logs::error( "Error getting queue length: {}", mayBeQueueLength.error() );
    }
}

void AICBCTSegmentationManager::deleteSubmittedTask()
{
    if ( !submittedTaskUID_.has_value() || submittedTaskApi_ != Api::old )
        return;

    applyConfigToDMAPI_();
    if ( auto mayBeStatus = DMAPI::abortTask( submittedTaskUID_.value() ) )
    {
        Logs::info( "Status {}", mayBeStatus.value().status );
    }
    else
    {
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Error,
              .name = s_tr( "Error happened" ),
              .texts = { { fmt::format( f_tr( "Error: {}" ), mayBeStatus.error() ) } } } );
    }
}

void AICBCTSegmentationManager::checkCachePathAvailability()
{
    const std::filesystem::path& cacheFolder = resultsCacheFolder_();

    // I am not thinking it is a good implementation.
    // But it is anyway for internal and temporary use.
    std::error_code ec;
    if ( !std::filesystem::exists( cacheFolder, ec ) )
    {
        std::filesystem::create_directory( cacheFolder, ec );
    }

    std::filesystem::path testFile = cacheFolder / "just_test_availability.txt";
    std::ofstream ofs( testFile, std::ios::out );
    ofs << "test" << std::endl;
    ofs.close();

    if ( std::filesystem::exists( testFile, ec ) )
    {
        std::filesystem::remove( testFile, ec );
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Ok,
              .name = s_tr( "Path is available and writable" ),
              .texts = { { s_tr( "Path is available and writable" ) } } } );
    }
    else
    {
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Error,
              .name = s_tr( "Path is not accessible" ),
              .texts = { { s_tr( "Path is not accessible" ) } } } );
    }
}
