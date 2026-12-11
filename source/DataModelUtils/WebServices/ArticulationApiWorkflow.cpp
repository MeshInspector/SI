#include "ArticulationApiWorkflow.h"

#include "CMSCommunication.h"

#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

namespace WebServices
{
namespace
{

const std::string clientName = "AI articulation (workflowJobs)";
const std::string cResultExtension = ".json";

std::string articulationEndpoint()
{
    return getEnvironment().webApiUrl + "/articulation";
}

std::optional<std::string> jawRole( JawType jawType )
{
    switch ( jawType )
    {
    case JawType::Upper:
        return "upper";
    case JawType::Lower:
        return "lower";
    default:
        return std::nullopt;
    }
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

MR::Expected<MR::AffineXf3f> parseTransform( const Json::Value& report )
{
    const std::string status = report["status"].isString() ? report["status"].asString() : std::string{};
    if ( status != "ok" )
    {
        const std::string error = report["error"].isString() ? report["error"].asString() : "unknown error";
        return MR::unexpected( fmt::format( "{}: the service reported a failed run: {}", clientName, error ) );
    }

    const auto& matrix = report["transform"]["matrix"];
    if ( !matrix.isArray() || matrix.size() != 3 )
        return MR::unexpected( fmt::format( "{}: the result carries no 3x4 transform matrix", clientName ) );

    MR::AffineXf3f xf;
    for ( int r = 0; r < 3; ++r )
    {
        const auto& row = matrix[r];
        if ( !row.isArray() || row.size() != 4 )
            return MR::unexpected( fmt::format( "{}: the result carries no 3x4 transform matrix", clientName ) );
        for ( int c = 0; c < 3; ++c )
            xf.A[r][c] = row[c].asFloat();
        xf.b[r] = row[3].asFloat();
    }

    const auto& network = report["network"];
    if ( network.isObject() && network["asked"].isBool() && !network["asked"].asBool() )
        Logs::warn( "{}: the articulation network was not asked; the answer is the coarse alignment only", clientName );

    return xf;
}

} // namespace

const WorkflowArticulationParams& getWorkflowArticulationParams()
{
    return MLHelpers::getConfig<WorkflowArticulationParams, "technical.WebServices.WorkflowArticulation">();
}

ArticulationApiWorkflow::ArticulationApiWorkflow(
    const WebJobsParams& params, const WorkflowArticulationParams& workflowParams )
  : endpoint_( articulationEndpoint() ), timeout_( params.timeout ), pollTimeout_( workflowParams.pollTimeout ),
    articulationModelId_( workflowParams.articulationModelId ), occlusalModelId_( workflowParams.occlusalModelId ),
    postprocess_( workflowParams.postprocess ), downloadDebugArtifacts_( workflowParams.downloadDebugArtifacts )
{}

MR::Expected<void> ArticulationApiWorkflow::createJob(
    const std::vector<ScanInput>& scans, const std::string& referenceId )
{
    jobId_.clear();
    uploadUrls_.clear();
    outputs_.clear();

    const auto caseCode = caseCodeForAiJob();
    if ( !caseCode )
        return MR::unexpected( caseCode.error() );

    Json::Value reqBody;
    reqBody["caseCode"] = *caseCode;
    reqBody["files"] = Json::Value( Json::arrayValue );
    for ( const auto& scan : scans )
    {
        const auto role = jawRole( scan.jawType );
        if ( !role )
            return MR::unexpected( fmt::format( "{}: scan '{}' has no jaw type", clientName, scan.filename ) );

        Json::Value file;
        file["name"] = scan.filename;
        file["role"] = *role;
        if ( scan.occlusalDir )
            file["occlusalDirection"] = serializeVector3f( *scan.occlusalDir );
        reqBody["files"].append( file );
    }
    reqBody["referenceId"] = referenceId;

    auto req = makeAuthorizedRequest( endpoint_, timeout_ );
    req.request.setBody( serializeJson( reqBody ) );
    Logs::Sensitive::info( "Request: createJob(): {}", reqBody.toStyledString() );

    auto resp = req.post();
    Logs::Sensitive::info( "Response: createJob(): {}", resp.toStyledString() );

    const auto respRes = WebServices::parseResponse( resp );
    if ( !respRes )
        return MR::unexpected( fmt::format( "Can't create articulation job: {}", respRes.error() ) );

    const auto& respText = respRes.value();
    if ( !respText["id"].isString() )
        return MR::unexpected( "Can't create articulation job because 'id' field does not exist" );
    jobId_ = respText["id"].asString();

    uploadUrls_.resize( scans.size() );
    for ( const auto& file : respText["files"] )
    {
        if ( !file["name"].isString() || !file["uploadUrl"].isString() )
            continue;
        for ( size_t i = 0; i < scans.size(); ++i )
        {
            if ( scans[i].filename == file["name"].asString() )
                uploadUrls_[i] = file["uploadUrl"].asString();
        }
    }
    for ( size_t i = 0; i < scans.size(); ++i )
    {
        if ( uploadUrls_[i].empty() )
            return MR::unexpected(
                fmt::format(
                    "{}: job {} response misses upload url for '{}'", clientName, jobId_, scans[i].filename ) );
    }

    Logs::info( "{}: job created; id: {}", clientName, jobId_ );
    return {};
}

MR::Expected<void> ArticulationApiWorkflow::uploadScan( size_t scanIndex, std::istream& scanData )
{
    if ( scanIndex >= uploadUrls_.size() )
        return MR::unexpected( fmt::format( "{}: no upload url for scan {}", clientName, scanIndex ) );
    return uploadStream( scanData, uploadUrls_[scanIndex] );
}

MR::Expected<void> ArticulationApiWorkflow::startJob()
{
    auto req =
        makeAuthorizedRequest( endpoint_ + "/" + jobId_ + "/start", timeout_, { { "Idempotency-Key", jobId_ } } );
    Json::Value reqBody;
    if ( !articulationModelId_.empty() )
        reqBody["articulationModelId"] = articulationModelId_;
    if ( !occlusalModelId_.empty() )
        reqBody["occlusalModelId"] = occlusalModelId_;
    reqBody["metadata"]["postprocess"] = postprocess_;
    req.request.setBody( serializeJson( reqBody ) );
    Logs::Sensitive::info( "Request: startJob(): {}", reqBody.toStyledString() );

    auto resp = req.post();
    Logs::Sensitive::info( "Response: startJob(): {}", resp.toStyledString() );

    if ( auto res = WebServices::parseResponseWithRequiredCode( resp ); !res )
        return MR::unexpected( fmt::format( "Can't start articulation job {}: {}", jobId_, res.error() ) );

    Logs::info( "{}: job {} started", clientName, jobId_ );
    return {};
}

MR::Expected<IArticulationApiClient::StatusInfo> ArticulationApiWorkflow::fetchStatus()
{
    auto req = makeAuthorizedRequest( endpoint_ + "/" + jobId_, timeout_ );
    auto resp = req.get();
    Logs::Sensitive::info( "Response: fetchStatus(): {}", resp.toStyledString() );

    const auto respRes = WebServices::parseResponse( resp );
    if ( !respRes )
        return MR::unexpected( fmt::format( "Articulation job {} check status error: {}", jobId_, respRes.error() ) );

    const auto& respText = respRes.value();
    const std::string statusStr = respText["status"].asString();
    const auto status = magic_enum::enum_cast<JobStatus>( statusStr );
    if ( !status )
        return MR::unexpected( fmt::format( "Articulation job {}: unknown status '{}'", jobId_, statusStr ) );

    StatusInfo out;
    out.status = *status;
    if ( *status == JobStatus::Failed )
    {
        if ( respText["error"].isString() )
            out.error = respText["error"].asString();
        Logs::error( "{}: job {} failed: {}", clientName, jobId_, out.error );
        return out;
    }

    if ( *status == JobStatus::Completed )
    {
        outputs_.clear();
        for ( const auto& output : respText["output"] )
        {
            OutputFile file;
            if ( output["name"].isString() )
                file.name = output["name"].asString();
            if ( output["downloadUrl"].isString() )
                file.downloadUrl = output["downloadUrl"].asString();
            Logs::info( "{}: job {} output: {}", clientName, jobId_, file.name );
            outputs_.push_back( std::move( file ) );
        }
    }
    return out;
}

MR::Expected<MR::AffineXf3f> ArticulationApiWorkflow::downloadUpperJawWorldMotion()
{
    const OutputFile* result = nullptr;
    for ( const auto& file : outputs_ )
    {
        if ( std::filesystem::path( file.name ).extension() == cResultExtension )
        {
            result = &file;
            break;
        }
    }
    if ( !result || result->downloadUrl.empty() )
        return MR::unexpected( fmt::format( "{}: job {} has no {} result", clientName, jobId_, cResultExtension ) );

    std::stringstream resultStream( std::ios::in | std::ios::out );
    if ( auto res = retrieveFile( result->downloadUrl, resultStream ); !res )
        return MR::unexpected( res.error() );

    if ( downloadDebugArtifacts_ )
    {
        std::error_code ec;
        auto debugFolder = std::filesystem::temp_directory_path( ec );
        debugFolder /= fmt::format( "SmileInspectorArticulation_{}", jobId_ );
        std::filesystem::create_directories( debugFolder, ec );
        {
            const auto savePath = debugFolder / std::filesystem::path( result->name ).filename();
            std::ofstream reportFile( savePath, std::ios::binary );
            reportFile << resultStream.str();
            if ( reportFile.good() )
                debugArtifactsFolder_ = debugFolder;
        }
        for ( const auto& file : outputs_ )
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

    auto jsonRes = MR::deserializeJsonValue( resultStream.str() );
    if ( !jsonRes )
        return MR::unexpected( fmt::format( "{}: cannot parse file with job result", clientName ) );
    Logs::Sensitive::info( "Articulation report: {}", jsonRes->toStyledString() );

    return parseTransform( jsonRes.value() );
}

MR::Expected<void> ArticulationApiWorkflow::retrieveFile( const std::string& downloadUrl, std::ostream& output ) const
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

MR::Expected<std::vector<ArticulationApiWorkflow::ModelInfo>> ArticulationApiWorkflow::listModels()
{
    auto req = makeAuthorizedRequest( articulationEndpoint() + "/models", getWebJobsParams().timeout );
    auto resp = req.get();

    const auto respRes = WebServices::parseResponse( resp );
    if ( !respRes )
        return MR::unexpected( fmt::format( "Can't list articulation models: {}", respRes.error() ) );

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
