#include "SegmentationApiLegacy.h"

namespace WebServices
{
static const std::string clientName = "Auto segmentation (jobs)";

SegmentationApiLegacy::SegmentationApiLegacy( const WebJobsParams& params ) : apiHandler_( params.url, params.timeout )
{}

MR::Expected<void> SegmentationApiLegacy::createJobs(
    const std::vector<ScanInput>& scans, const std::string& referenceId )
{
    referenceId_ = referenceId;

    std::vector<std::filesystem::path> filenames;
    filenames.reserve( scans.size() );
    for ( const auto& scan : scans )
        filenames.emplace_back( scan.filename );

    auto initRes = apiHandler_.initiateSession( "SEGMENTATION", filenames );
    if ( !initRes.has_value() )
        return MR::unexpected( initRes.error() );

    uploadLinks_ = std::move( initRes.value() );
    if ( uploadLinks_.size() != scans.size() )
        return MR::unexpected(
            fmt::format(
                "{}: service returned {} upload links for {} scans", clientName, uploadLinks_.size(), scans.size() ) );

    return {};
}

MR::Expected<void> SegmentationApiLegacy::uploadScan( size_t scanIndex, std::istream& scanData )
{
    if ( scanIndex >= uploadLinks_.size() )
        return MR::unexpected( fmt::format( "{}: no upload link for scan {}", clientName, scanIndex ) );
    return apiHandler_.executeFileUpload( uploadLinks_[scanIndex], scanData );
}

MR::Expected<void> SegmentationApiLegacy::startJobs( const StartParams& params )
{
    CloudSegmentationApi::SegmentationTaskStartInfo info;
    info.occlusionDir = params.occlusionDirGlobal;
    info.referenceId = referenceId_;
    for ( const auto& up : uploadLinks_ )
        info.fileIds.push_back( up.id );

    auto res = apiHandler_.initiateSegmentationTask( info );
    if ( !res.has_value() )
        return MR::unexpected( res.error() );
    return {};
}

MR::Expected<ISegmentationApiClient::StatusInfo> SegmentationApiLegacy::fetchStatus()
{
    auto res = apiHandler_.fetchSegmentationStatus();
    if ( !res.has_value() )
        return MR::unexpected( res.error() );

    const auto& info = res.value();
    StatusInfo out;
    switch ( info.status )
    {
    case CloudSegmentationApi::TaskStatus::Completed:
        if ( info.output.size() == uploadLinks_.size() )
        {
            downloadLinks_ = info.output;
            out.status = WorkflowJobs::Status::Completed;
        }
        else
        {
            out.status = WorkflowJobs::Status::Started;
        }
        if ( !info.meta.appVersion.empty() || !info.meta.engineVersion.empty() )
            Logs::info(
                "{} service info: app ver. {}, engine ver. {}", clientName, info.meta.appVersion,
                info.meta.engineVersion );
        break;
    case CloudSegmentationApi::TaskStatus::Created:
        out.status = WorkflowJobs::Status::Created;
        break;
    case CloudSegmentationApi::TaskStatus::Started:
        out.status = WorkflowJobs::Status::Started;
        break;
    case CloudSegmentationApi::TaskStatus::Failed:
    default:
        out.status = WorkflowJobs::Status::Failed;
        break;
    }
    return out;
}

MR::Expected<ISegmentationApiClient::ResultFile> SegmentationApiLegacy::downloadResult(
    size_t scanIndex, std::ostream& output )
{
    if ( scanIndex >= uploadLinks_.size() )
        return MR::unexpected( fmt::format( "{}: unknown scan {}", clientName, scanIndex ) );

    const auto& inputId = uploadLinks_[scanIndex].id;
    auto it = std::find_if(
        downloadLinks_.cbegin(), downloadLinks_.cend(),
        [&inputId]( const CloudSegmentationApi::FileDownloadInfo& info ) { return info.inputFileId == inputId; } );
    if ( it == downloadLinks_.cend() )
        return MR::unexpected( fmt::format( "{}: no result for scan {}", clientName, scanIndex ) );

    auto res = apiHandler_.retrieveFile( it->downloadUrl, output );
    if ( !res.has_value() )
        return MR::unexpected( res.error() );

    return ResultFile{ it->name };
}

} // namespace WebServices
