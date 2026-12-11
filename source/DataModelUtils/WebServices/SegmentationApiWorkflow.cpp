#include "SegmentationApiWorkflow.h"

#include "CMSCommunication.h"

#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

namespace WebServices
{
namespace
{

const std::string clientName = "Auto segmentation (workflowJobs)";
const std::string cResultExtension = ".bin";

std::string segmentationEndpoint()
{
    return getEnvironment().webApiUrl + "/segmentation";
}

MR::Expected<void> uploadStream( std::istream& data, const std::string& url )
{
    // [todo] - do not use intermediate files at future when WebRequest will be ready
    const auto tmpFolder = MR::UniqueTemporaryFolder();
    const std::filesystem::path tempFile = tmpFolder / u8"temp_forupload.tmp";
    {
        std::ofstream tf( tempFile, std::ios::binary );
        tf << data.rdbuf();
    }

    const auto res = WebServices::uploadFile( tempFile, url );
    if ( !res )
        return MR::unexpected( res.error() );
    return {};
}

} // namespace

const WorkflowSegmentationParams& getWorkflowSegmentationParams()
{
    return MLHelpers::getConfig<WorkflowSegmentationParams, "technical.WebServices.WorkflowSegmentation">();
}

SegmentationApiWorkflow::SegmentationApiWorkflow(
    const WebJobsParams& params, const WorkflowSegmentationParams& workflowParams )
  : endpoint_( segmentationEndpoint() ), timeout_( params.timeout ), method_( workflowParams.method ),
    pollTimeout_( workflowParams.pollTimeout ), occlusalModelId_( workflowParams.occlusalModelId ),
    cylindricalModelId_( workflowParams.cylindricalModelId ),
    downloadDebugArtifacts_( workflowParams.downloadDebugArtifacts )
{}

MR::Expected<void> SegmentationApiWorkflow::createJobs(
    const std::vector<ScanInput>& scans, const std::string& referenceId )
{
    jobs_.clear();
    jobs_.reserve( scans.size() );

    const auto caseCode = caseCodeForAiJob();
    if ( !caseCode )
        return MR::unexpected( caseCode.error() );

    for ( const auto& scan : scans )
    {
        Job job;
        job.metadata["method"] = std::string( magic_enum::enum_name( method_ ) );

        Json::Value reqBody;
        reqBody["caseCode"] = *caseCode;
        reqBody["files"] = Json::Value( Json::arrayValue );
        Json::Value scanFile;
        scanFile["name"] = scan.filename;
        reqBody["files"].append( scanFile );
        reqBody["referenceId"] = referenceId;

        if ( scan.jawType == JawType::Lower || scan.jawType == JawType::Upper )
        {
            job.metadata["jawType"] = toString( scan.jawType );
        }
        if ( scan.occlusalDir )
            reqBody["occlusal"] = serializeVector3f( *scan.occlusalDir );

        auto req = makeAuthorizedRequest( endpoint_, timeout_ );
        req.request.setBody( serializeJson( reqBody ) );
        Logs::Sensitive::info( "Request: createJobs(): {}", reqBody.toStyledString() );

        auto resp = req.post();
        Logs::Sensitive::info( "Response: createJobs(): {}", resp.toStyledString() );

        const auto respRes = WebServices::parseResponse( resp );
        if ( !respRes )
            return MR::unexpected( fmt::format( "Can't create segmentation job: {}", respRes.error() ) );

        const auto& respText = respRes.value();
        if ( !respText["id"].isString() )
            return MR::unexpected( "Can't create segmentation job because 'id' field does not exist" );
        job.id = respText["id"].asString();

        for ( const auto& file : respText["files"] )
        {
            if ( !file["name"].isString() || !file["uploadUrl"].isString() )
                continue;
            if ( file["name"].asString() == scan.filename )
                job.scanUploadUrl = file["uploadUrl"].asString();
        }
        if ( job.scanUploadUrl.empty() )
            return MR::unexpected( fmt::format( "{}: job {} response misses the upload url", clientName, job.id ) );

        Logs::info( "{}: job created; id: {}, scan: {}", clientName, job.id, scan.filename );
        jobs_.push_back( std::move( job ) );
    }
    return {};
}

MR::Expected<void> SegmentationApiWorkflow::uploadScan( size_t scanIndex, std::istream& scanData )
{
    if ( scanIndex >= jobs_.size() )
        return MR::unexpected( fmt::format( "{}: no job for scan {}", clientName, scanIndex ) );
    auto& job = jobs_[scanIndex];

    return uploadStream( scanData, job.scanUploadUrl );
}

MR::Expected<void> SegmentationApiWorkflow::startJobs( const StartParams& )
{
    for ( auto& job : jobs_ )
    {
        auto req =
            makeAuthorizedRequest( endpoint_ + "/" + job.id + "/start", timeout_, { { "Idempotency-Key", job.id } } );
        Json::Value reqBody;
        if ( !occlusalModelId_.empty() )
            reqBody["occlusalModelId"] = occlusalModelId_;
        if ( !cylindricalModelId_.empty() )
            reqBody["cylindricalModelId"] = cylindricalModelId_;
        reqBody["metadata"] = job.metadata;
        req.request.setBody( serializeJson( reqBody ) );
        Logs::Sensitive::info( "Request: startJobs(): {}", reqBody.toStyledString() );

        auto resp = req.post();
        Logs::Sensitive::info( "Response: startJobs(): {}", resp.toStyledString() );

        if ( auto res = WebServices::parseResponseWithRequiredCode( resp ); !res )
            return MR::unexpected( fmt::format( "Can't start segmentation job {}: {}", job.id, res.error() ) );

        Logs::info( "{}: job {} started", clientName, job.id );
    }
    return {};
}

MR::Expected<ISegmentationApiClient::StatusInfo> SegmentationApiWorkflow::fetchStatus()
{
    StatusInfo out;
    out.status = JobStatus::Completed;

    for ( auto& job : jobs_ )
    {
        if ( job.completed )
            continue;

        auto req = makeAuthorizedRequest( endpoint_ + "/" + job.id, timeout_ );
        auto resp = req.get();
        Logs::Sensitive::info( "Response: fetchStatus(): {}", resp.toStyledString() );

        const auto respRes = WebServices::parseResponse( resp );
        if ( !respRes )
            return MR::unexpected(
                fmt::format( "Segmentation job {} check status error: {}", job.id, respRes.error() ) );

        const auto& respText = respRes.value();
        const std::string statusStr = respText["status"].asString();
        const auto status = magic_enum::enum_cast<JobStatus>( statusStr );
        if ( !status )
            return MR::unexpected( fmt::format( "Segmentation job {}: unknown status '{}'", job.id, statusStr ) );

        if ( *status == JobStatus::Failed )
        {
            out.status = JobStatus::Failed;
            if ( respText["error"].isString() )
                out.error = respText["error"].asString();
            Logs::error( "{}: job {} failed: {}", clientName, job.id, out.error );
            return out;
        }

        if ( *status == JobStatus::Completed )
        {
            job.outputs.clear();
            for ( const auto& output : respText["output"] )
            {
                OutputFile file;
                if ( output["name"].isString() )
                    file.name = output["name"].asString();
                if ( output["downloadUrl"].isString() )
                    file.downloadUrl = output["downloadUrl"].asString();
                Logs::info( "{}: job {} output: {}", clientName, job.id, file.name );
                job.outputs.push_back( std::move( file ) );
            }
            job.completed = true;
            continue;
        }

        out.status = *status;
    }
    return out;
}

MR::Expected<ISegmentationApiClient::ResultFile> SegmentationApiWorkflow::downloadResult(
    size_t scanIndex, std::ostream& output )
{
    if ( scanIndex >= jobs_.size() )
        return MR::unexpected( fmt::format( "{}: no job for scan {}", clientName, scanIndex ) );
    const auto& job = jobs_[scanIndex];

    const OutputFile* result = nullptr;
    for ( const auto& file : job.outputs )
    {
        if ( std::filesystem::path( file.name ).extension() == cResultExtension )
        {
            result = &file;
            break;
        }
    }
    if ( !result || result->downloadUrl.empty() )
        return MR::unexpected( fmt::format( "{}: job {} has no {} result", clientName, job.id, cResultExtension ) );

    if ( auto res = retrieveFile( result->downloadUrl, output ); !res )
        return MR::unexpected( res.error() );

    if ( downloadDebugArtifacts_ )
    {
        std::error_code ec;
        auto debugFolder = std::filesystem::temp_directory_path( ec );
        debugFolder /= fmt::format( "SmileInspectorSegmentation_{}", job.id );
        std::filesystem::create_directories( debugFolder, ec );
        for ( const auto& file : job.outputs )
        {
            if ( &file == result || file.downloadUrl.empty() )
                continue;
            const auto savePath = debugFolder / std::filesystem::path( file.name ).filename();
            if ( auto res = WebServices::downloadFile( file.downloadUrl, savePath, {}, {}, timeout_ ) )
            {
                Logs::info( "{}: debug artifact saved: {}", clientName, PathUtils::pathToString( savePath ) );
                debugArtifactsFolder_ = debugFolder;
            }
            else
            {
                Logs::error( "{}: failed to download debug artifact {}: {}", clientName, file.name, res.error() );
            }
        }
    }

    return ResultFile{ std::filesystem::path( result->name ).filename().string() };
}

MR::Expected<void> SegmentationApiWorkflow::retrieveFile( const std::string& downloadUrl, std::ostream& output ) const
{
    // [todo] remove intermediate file save when WebRequest will be able to expose direct STD streams support
    const auto tmpFolder = MR::UniqueTemporaryFolder();
    const std::filesystem::path savePath = tmpFolder / u8"download.tmp";

    const auto resDownload = WebServices::downloadFile( downloadUrl, savePath, {}, {}, timeout_ );
    if ( !resDownload )
        return MR::unexpected( resDownload.error() );

    std::ifstream tempFile( savePath, std::ios_base::binary | std::ios_base::in );
    if ( !tempFile.good() )
        return MR::unexpected( "retrieveFile is not good" );

    output << tempFile.rdbuf();
    output.flush();
    return {};
}

MR::Expected<std::vector<SegmentationApiWorkflow::ModelInfo>> SegmentationApiWorkflow::listModels()
{
    auto req = makeAuthorizedRequest( segmentationEndpoint() + "/models", getWebJobsParams().timeout );
    auto resp = req.get();

    const auto respRes = WebServices::parseResponse( resp );
    if ( !respRes )
        return MR::unexpected( fmt::format( "Can't list segmentation models: {}", respRes.error() ) );

    std::vector<ModelInfo> out;
    for ( const auto& model : respRes.value()["models"] )
    {
        ModelInfo info;
        if ( model["id"].isString() )
            info.id = model["id"].asString();
        if ( model["type"].isString() )
            info.type = model["type"].asString();
        if ( model["name"].isString() )
            info.name = model["name"].asString();
        if ( model["deprecated"].isBool() )
            info.deprecated = model["deprecated"].asBool();
        if ( model["default"].isBool() )
            info.isDefault = model["default"].asBool();
        out.push_back( std::move( info ) );
    }
    return out;
}

} // namespace WebServices
