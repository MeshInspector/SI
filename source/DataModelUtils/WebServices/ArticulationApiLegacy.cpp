#include "ArticulationApiLegacy.h"

#include "MRMesh/MRSerializer.h"

namespace WebServices
{
static const std::string clientName = "AI articulation (jobs)";

ArticulationApiLegacy::ArticulationApiLegacy( const WebJobsParams& params ) : apiHandler_( params.url, params.timeout )
{}

MR::Expected<void> ArticulationApiLegacy::createJob(
    const std::vector<ScanInput>& scans, const std::string& referenceId )
{
    referenceId_ = referenceId;
    scans_ = scans;
    resultDownloadUrl_.clear();

    std::vector<std::filesystem::path> filenames;
    filenames.reserve( scans.size() );
    for ( const auto& scan : scans )
        filenames.emplace_back( scan.filename );

    auto initRes = apiHandler_.initiateSession( "ARTICULATION", filenames );
    if ( !initRes.has_value() )
        return MR::unexpected( initRes.error() );

    uploadLinks_ = std::move( initRes.value() );
    if ( uploadLinks_.size() != scans.size() )
        return MR::unexpected(
            fmt::format(
                "{}: service returned {} upload links for {} scans", clientName, uploadLinks_.size(), scans.size() ) );

    return {};
}

MR::Expected<void> ArticulationApiLegacy::uploadScan( size_t scanIndex, std::istream& scanData )
{
    if ( scanIndex >= uploadLinks_.size() )
        return MR::unexpected( fmt::format( "{}: no upload link for scan {}", clientName, scanIndex ) );
    return apiHandler_.executeFileUpload( uploadLinks_[scanIndex], scanData );
}

MR::Expected<void> ArticulationApiLegacy::startJob()
{
    CloudSegmentationApi::ArticulationTaskStartInfo info;
    for ( size_t i = 0; i < scans_.size() && i < uploadLinks_.size(); ++i )
    {
        auto& scanInfo = scans_[i].jawType == JawType::Upper ? info.upper : info.lower;
        scanInfo.fileId = uploadLinks_[i].id;
        scanInfo.occlusalDirection = scans_[i].occlusalDir;
    }
    if ( info.lower.fileId.empty() || info.upper.fileId.empty() )
        return MR::unexpected( fmt::format( "{}: both lower and upper scans are required", clientName ) );
    info.referenceId = referenceId_;

    auto res = apiHandler_.initiateArticulationTask( info );
    if ( !res.has_value() )
        return MR::unexpected( res.error() );
    return {};
}

MR::Expected<IArticulationApiClient::StatusInfo> ArticulationApiLegacy::fetchStatus()
{
    auto res = apiHandler_.fetchArticulationStatus();
    if ( !res.has_value() )
        return MR::unexpected( res.error() );

    const auto& info = res.value();
    StatusInfo out;
    switch ( info.status )
    {
    case CloudSegmentationApi::TaskStatus::Completed:
        if ( info.output.empty() )
        {
            out.status = WorkflowJobs::Status::Failed;
            out.error = "Articulation is completed but result is empty.";
        }
        else
        {
            resultDownloadUrl_ = info.output.front().downloadUrl;
            out.status = WorkflowJobs::Status::Completed;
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

MR::Expected<MR::AffineXf3f> ArticulationApiLegacy::downloadUpperJawWorldMotion()
{
    if ( resultDownloadUrl_.empty() )
        return MR::unexpected( fmt::format( "{}: received no URL with job result", clientName ) );

    std::stringstream resultStream( std::ios::in | std::ios::out );
    if ( auto res = apiHandler_.retrieveFile( resultDownloadUrl_, resultStream ); !res.has_value() )
        return MR::unexpected( res.error() );

    auto jsonRes = MR::deserializeJsonValue( resultStream.str() );
    if ( !jsonRes )
        return MR::unexpected( fmt::format( "{}: cannot parse file with job result", clientName ) );

    CloudSegmentationApi::ArticulationTaskInfo::Content content;
    MLHelpers::JsonReflection::deserializeObject( content, jsonRes.value() );
    const MR::AffineXf3f xf = content.xf;
    return xf.inverse();
}

} // namespace WebServices
