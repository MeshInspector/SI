#pragma once

#include "ArticulationApiClient.h"
#include "WebApi.h"
#include "WorkflowJobs.h"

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
    MR::Expected<void> uploadScan( const size_t scanIndex, std::istream& scanData ) override;
    MR::Expected<void> startJob() override;
    MR::Expected<StatusInfo> fetchStatus() override;
    MR::Expected<MR::AffineXf3f> downloadUpperJawWorldMotion() override;

    std::filesystem::path debugArtifactsFolder() const override { return debugArtifactsFolder_; }
    std::chrono::seconds pollTimeout() const override { return pollTimeout_; }

    DATAMODELUTILS_API static MR::Expected<std::vector<WorkflowJobs::ModelInfo>> listModels();
private:
    WorkflowJobs::Service service_;
    std::chrono::seconds pollTimeout_{ 300 };
    std::string articulationModelId_;
    std::string occlusalModelId_;
    bool postprocess_ = true;
    bool downloadDebugArtifacts_ = false;
    std::filesystem::path debugArtifactsFolder_;

    std::string jobId_;
    std::vector<std::string> uploadUrls_;
    std::vector<WorkflowJobs::OutputFile> outputs_;
};

} // namespace WebServices
