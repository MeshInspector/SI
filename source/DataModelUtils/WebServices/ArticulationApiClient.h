#pragma once

#include "../exports.h"
#include "WebSettings.h"

namespace WebServices
{

struct WorkflowArticulationParams;

class IArticulationApiClient
{
public:
    virtual ~IArticulationApiClient() = default;

    enum class JobStatus
    {
        Created,
        Started,
        Completed,
        Failed
    };

    struct ScanInput
    {
        std::string filename;
        JawType jawType = JawType::Unknown;
        std::optional<MR::Vector3f> occlusalDir;
    };

    struct StatusInfo
    {
        JobStatus status = JobStatus::Created;
        std::string error;
    };

    virtual MR::Expected<void> createJob( const std::vector<ScanInput>& scans, const std::string& referenceId ) = 0;
    virtual MR::Expected<void> uploadScan( size_t scanIndex, std::istream& scanData ) = 0;
    virtual MR::Expected<void> startJob() = 0;
    virtual MR::Expected<StatusInfo> fetchStatus() = 0;
    virtual MR::Expected<MR::AffineXf3f> downloadUpperJawWorldMotion() = 0;
    virtual std::filesystem::path debugArtifactsFolder() const { return {}; }
    // Whether the service is told the occlusal direction of each scan, or works it out off the scan itself
    virtual bool needsOcclusalDirection() const { return false; }
    virtual std::chrono::seconds pollTimeout() const = 0;
};

DATAMODELUTILS_API std::unique_ptr<IArticulationApiClient> makeArticulationApiClient(
    const WebJobsParams& params, const WorkflowArticulationParams& workflowParams );

} // namespace WebServices
