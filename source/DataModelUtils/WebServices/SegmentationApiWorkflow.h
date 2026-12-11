#pragma once

#include "SegmentationApiClient.h"
#include "WebApi.h"

namespace WebServices
{

enum class SegmentationMethod
{
    occlusal,
    cylindrical
};

struct WorkflowSegmentationParams
{
    SegmentationMethod method = SegmentationMethod::cylindrical;
    int pollTimeout = 300;
    std::string occlusalModelId;
    std::string cylindricalModelId;
    bool downloadDebugArtifacts = false;
    MLHELPERS_REFLECTED(("Method", method) ("PollTimeout", pollTimeout) ("OcclusalModelId", occlusalModelId) ("CylindricalModelId", cylindricalModelId) ("DownloadDebugArtifacts", downloadDebugArtifacts))
};

DATAMODELUTILS_API const WorkflowSegmentationParams& getWorkflowSegmentationParams();

class SegmentationApiWorkflow : public ISegmentationApiClient
{
public:
    SegmentationApiWorkflow( const WebJobsParams& params, const WorkflowSegmentationParams& workflowParams );

    MR::Expected<void> createJobs( const std::vector<ScanInput>& scans, const std::string& referenceId ) override;
    MR::Expected<void> uploadScan( size_t scanIndex, std::istream& scanData ) override;
    MR::Expected<void> startJobs( const StartParams& params ) override;
    MR::Expected<StatusInfo> fetchStatus() override;
    MR::Expected<ResultFile> downloadResult( size_t scanIndex, std::ostream& output ) override;

    std::filesystem::path debugArtifactsFolder() const override { return debugArtifactsFolder_; }
    std::chrono::seconds pollTimeout() const override { return pollTimeout_; }

    struct ModelInfo
    {
        std::string id;
        std::string type;
        std::string name;
        bool deprecated = false;
        bool isDefault = false;
    };
    DATAMODELUTILS_API static MR::Expected<std::vector<ModelInfo>> listModels();
private:
    struct OutputFile
    {
        std::string name;
        std::string downloadUrl;
    };
    struct Job
    {
        std::string id;
        std::string scanUploadUrl;
        Json::Value metadata;
        bool completed = false;
        std::vector<OutputFile> outputs;
    };

    std::string endpoint_;
    int timeout_ = 60000;
    SegmentationMethod method_ = SegmentationMethod::cylindrical;
    std::chrono::seconds pollTimeout_{ 300 };
    std::string occlusalModelId_;
    std::string cylindricalModelId_;
    bool downloadDebugArtifacts_ = false;
    std::filesystem::path debugArtifactsFolder_;
    std::vector<Job> jobs_;

    MR::Expected<void> retrieveFile( const std::string& downloadUrl, std::ostream& output ) const;
};

} // namespace WebServices
