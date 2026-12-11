#pragma once

#include "../exports.h"
#include "WebSettings.h"

namespace WebServices
{

struct WorkflowSegmentationParams;

class ISegmentationApiClient
{
public:
    virtual ~ISegmentationApiClient() = default;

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

    struct StartParams
    {
        std::optional<MR::Vector3f> occlusionDirGlobal;
    };

    struct StatusInfo
    {
        JobStatus status = JobStatus::Created;
        std::string error;
    };

    struct ResultFile
    {
        std::string name;
    };

    virtual MR::Expected<void> createJobs( const std::vector<ScanInput>& scans, const std::string& referenceId ) = 0;
    virtual MR::Expected<void> uploadScan( size_t scanIndex, std::istream& scanData ) = 0;
    virtual MR::Expected<void> startJobs( const StartParams& params ) = 0;
    virtual MR::Expected<StatusInfo> fetchStatus() = 0;
    virtual MR::Expected<ResultFile> downloadResult( size_t scanIndex, std::ostream& output ) = 0;
    virtual std::filesystem::path debugArtifactsFolder() const { return {}; }
    virtual std::chrono::seconds pollTimeout() const = 0;
};

DATAMODELUTILS_API std::unique_ptr<ISegmentationApiClient> makeSegmentationApiClient(
    const WebJobsParams& params, const WorkflowSegmentationParams& workflowParams );

} // namespace WebServices
