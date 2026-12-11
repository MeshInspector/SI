#pragma once

#include "ArticulationApiClient.h"
#include "WebApi.h"

namespace WebServices
{

class ArticulationApiLegacy : public IArticulationApiClient
{
public:
    explicit ArticulationApiLegacy( const WebJobsParams& params );

    MR::Expected<void> createJob( const std::vector<ScanInput>& scans, const std::string& referenceId ) override;
    MR::Expected<void> uploadScan( size_t scanIndex, std::istream& scanData ) override;
    MR::Expected<void> startJob() override;
    MR::Expected<StatusInfo> fetchStatus() override;
    MR::Expected<MR::AffineXf3f> downloadUpperJawWorldMotion() override;
    std::chrono::seconds pollTimeout() const override { return std::chrono::seconds( 300 ); }
    bool needsOcclusalDirection() const override { return true; }
private:
    CloudSegmentationApi apiHandler_;
    std::string referenceId_;
    std::vector<ScanInput> scans_;
    std::vector<CloudSegmentationApi::FileUploadInfo> uploadLinks_;
    std::string resultDownloadUrl_;
};

} // namespace WebServices
