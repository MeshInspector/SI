#pragma once

#include "../exports.h"

#include "SegmentationApiClient.h"
#include "SegmentationApiWorkflow.h"
#include "WebSettings.h"

namespace WebServices
{

class SegmentationProcessor
{
public:
    struct JawScanForSegmentation
    {
        std::shared_ptr<const MR::Mesh> mesh;
        MR::AffineXf3f xf;
    };

    DATAMODELUTILS_API SegmentationProcessor(
        const WebJobsParams& params,
        const WorkflowSegmentationParams& workflowParams = getWorkflowSegmentationParams() );
    DATAMODELUTILS_API ~SegmentationProcessor();

    DATAMODELUTILS_API void initialize(
        const std::map<JawType, JawScanForSegmentation>& jawScans, const std::optional<MR::Vector3f>& occlusionDir,
        bool useUpper, bool useLower, std::string uniqueId );

    // Runs the whole process, telling @p cb after every step how far it has come. Returns false if the
    // callback asked to stop - the only way a caller has of cancelling the wait.
    DATAMODELUTILS_API bool executeCycle( const JobProgressCallback cb = {} );

    DATAMODELUTILS_API std::pair<int, std::string> retrieveStatus() const;
    std::map<ToothID, MR::FaceBitSet> retrieveResult( bool upper ) const
    {
        return upper ? upperJawSegmentationData_ : lowerJawSegmentationData_;
    };
    std::filesystem::path retrieveDebugArtifactsFolder() const { return apiClient_->debugArtifactsFolder(); }
    struct MeshInfo
    {
        MR::Mesh mesh;
        MR::FaceMap new2old;
    };
    std::vector<MeshInfo> meshExports_{};
private:
    std::unique_ptr<ISegmentationApiClient> apiClient_;

    std::map<JawType, JawScanForSegmentation> jawScans_;
    std::optional<MR::Vector3f> occlusionDir_;
    bool processUpperJaw_ = true;
    bool processLowerJaw_ = true;
    std::string jobUniqueId_;
    std::vector<std::stringstream> temporaryFiles_{};

    std::vector<ISegmentationApiClient::ScanInput> scanInputs_{};
    std::vector<std::string> resultNames_{};

    std::map<ToothID, MR::FaceBitSet> upperJawSegmentationData_{};
    std::map<ToothID, MR::FaceBitSet> lowerJawSegmentationData_{};

    int maxPollRetries_ = 200;
    int currentRetryCount_ = 0;
    std::chrono::seconds pollInterval_ = std::chrono::seconds( 3 );
    std::chrono::time_point<std::chrono::system_clock> nextPollTime_;

    mutable std::mutex mutex_;
    std::atomic<int> currentStage_ = 0;
    std::string lastStatusMessage_;
    std::chrono::system_clock::time_point segmentationStartTime_{};

    static constexpr int segmentationErrorStage = -1;

    void updateLastMessage_( std::string );
    void reportRequestError_( std::string, std::string msgPrefix = std::string{} );
    std::string retrieveLastMessage_() const;

    using ClientState = void ( SegmentationProcessor::* )();
    ClientState step_ = &SegmentationProcessor::fetchUploadUrl_;

    // Moves on to @p state and says which stage that is; a failure says its own thing instead
    void advanceToStage_( const ClientState state );

    // Runs one step and says whether another one follows; only executeCycle drives it
    bool refreshState_();
    // Tells @p cb where process stands; false if it asked to stop
    bool reportProgress_( const JobProgressCallback& cb ) const;

    void fetchUploadUrl_();
    void prepareScanData_();
    void executeScanUpload_();
    void beginSegmentationProcess_();
    void monitorSegmentationJob_();
    void downloadSegmentationResults_();
    void processSegmentationResult_();
    void finalizeSegmentation_();
    void handleErrorState_();
};

std::map<ToothID, MR::FaceBitSet> extractBinResult( std::istream& input, bool isUpperJaw );

} // namespace WebServices
