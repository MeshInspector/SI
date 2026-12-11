#pragma once

#include "ArticulationApiClient.h"
#include "WebApi.h"

namespace WebServices
{

struct WorkflowArticulationParams
{
    int pollTimeout = 300;
    std::string articulationModelId;
    std::string occlusalModelId;
    bool postprocess = true;
    bool downloadDebugArtifacts = false;
    MLHELPERS_REFLECTED(("PollTimeout", pollTimeout) ("ArticulationModelId", articulationModelId) ("OcclusalModelId", occlusalModelId) ("Postprocess", postprocess) ("DownloadDebugArtifacts", downloadDebugArtifacts))
};

DATAMODELUTILS_API const WorkflowArticulationParams& getWorkflowArticulationParams();

class ArticulationApiWorkflow : public IArticulationApiClient
{
public:
    ArticulationApiWorkflow( const WebJobsParams& params, const WorkflowArticulationParams& workflowParams );

    MR::Expected<void> createJob( const std::vector<ScanInput>& scans, const std::string& referenceId ) override;
    MR::Expected<void> uploadScan( size_t scanIndex, std::istream& scanData ) override;
    MR::Expected<void> startJob() override;
    MR::Expected<StatusInfo> fetchStatus() override;
    MR::Expected<MR::AffineXf3f> downloadUpperJawWorldMotion() override;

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

    std::string endpoint_;
    int timeout_ = 60000;
    std::chrono::seconds pollTimeout_{ 300 };
    std::string articulationModelId_;
    std::string occlusalModelId_;
    bool postprocess_ = true;
    bool downloadDebugArtifacts_ = false;
    std::filesystem::path debugArtifactsFolder_;

    std::string jobId_;
    std::vector<std::string> uploadUrls_;
    std::vector<OutputFile> outputs_;

    MR::Expected<void> retrieveFile( const std::string& downloadUrl, std::ostream& output ) const;
};

} // namespace WebServices
