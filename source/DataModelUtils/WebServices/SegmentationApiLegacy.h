#pragma once

#include "SegmentationApiClient.h"
#include "WebApi.h"

namespace WebServices
{

class SegmentationApiLegacy : public ISegmentationApiClient
{
public:
    explicit SegmentationApiLegacy( const WebJobsParams& params );

    MR::Expected<void> createJobs( const std::vector<ScanInput>& scans, const std::string& referenceId ) override;
    MR::Expected<void> uploadScan( size_t scanIndex, std::istream& scanData ) override;
    MR::Expected<void> startJobs( const StartParams& params ) override;
    MR::Expected<StatusInfo> fetchStatus() override;
    MR::Expected<ResultFile> downloadResult( size_t scanIndex, std::ostream& output ) override;
    std::chrono::seconds pollTimeout() const override { return std::chrono::seconds( 60 ); }
private:
    CloudSegmentationApi apiHandler_;
    std::string referenceId_;
    std::vector<CloudSegmentationApi::FileUploadInfo> uploadLinks_;
    std::vector<CloudSegmentationApi::FileDownloadInfo> downloadLinks_;
};

} // namespace WebServices
