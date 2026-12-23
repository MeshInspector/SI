#pragma once

#include "../exports.h"

#include "ArticulationApiClient.h"
#include "ArticulationApiWorkflow.h"
#include "WebSettings.h"

#include "DataModel/JawPair.h"

#include "MRMesh/MRMesh.h"

namespace WebServices
{

class ArticulationProcessor
{
public:
    DATAMODELUTILS_API ArticulationProcessor(
        const WebJobsParams& params,
        const WorkflowArticulationParams& workflowParams = getWorkflowArticulationParams() );

    DATAMODELUTILS_API void initialize(
        const std::shared_ptr<DataModel::JawPair>& jawPair, std::string referenceId,
        const bool useGlobalOcclusalDirection );
    // Runs the whole process, telling @p cb after every step how far it has come. Returns false if the
    // callback asked to stop - the only way a caller has of cancelling the wait.
    DATAMODELUTILS_API bool executeCycle( const JobProgressCallback cb = {} );

    static constexpr int failureStageNumber = -1;
    DATAMODELUTILS_API std::pair<int, std::string> retrieveStatus() const;
    MR::AffineXf3f retrieveResult() const { return upperJawWorldMotion_; }
    std::filesystem::path retrieveDebugArtifactsFolder() const { return apiClient_->debugArtifactsFolder(); }
private:
    std::unique_ptr<IArticulationApiClient> apiClient_;

    struct JawScanInput
    {
        MR::Mesh mesh; // copied when job starts, already in frame service takes
        JawType jawType = JawType::Unknown;
    };
    std::vector<JawScanInput> jawScans_;
    std::optional<MR::Vector3f> occlusionDirection_;
    std::string referenceId_;

    std::vector<IArticulationApiClient::ScanInput> scanInputs_;
    std::vector<std::stringstream> temporaryFiles_;
    MR::AffineXf3f upperJawWorldMotion_;

    int maxPollRetries_ = 100;
    int currentRetryCount_ = 0;
    std::chrono::seconds pollInterval_ = std::chrono::seconds( 3 );
    std::chrono::time_point<std::chrono::system_clock> nextPollTime_;
    std::chrono::system_clock::time_point articulationStartTime_;

    mutable std::mutex mutex_;
    std::atomic_int currentStage_ = 0;
    std::string statusMessage_;

    using ArticulationStage = void ( ArticulationProcessor::* )();
    ArticulationStage currentStageAction_ = nullptr;

    void prepareScansForUpload_();
    void createArticulationJob_();
    void executeScanUpload_();
    void beginArticulationProcess_();
    void monitorArticulationJob_();
    void fetchArticulationResult_();
    void finalizeProcess_();
    void processFailure_();

    // Moves on to @p action and says which stage that is; a failure says its own thing instead
    void advanceToStage_( const ArticulationStage action );

    // Runs one step and says whether another one follows; only executeCycle drives it
    bool refreshState_();
    // Tells @p cb where process stands; false if it asked to stop
    bool reportProgress_( const JobProgressCallback& cb ) const;

    void updateStatusMessage_( std::string message );
    void reportRequestError_( std::string error, std::string msgPrefix = std::string{} );
};

} // namespace WebServices
