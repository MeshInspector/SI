#include "ArticulationApiWorkflow.h"

#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRSerializer.h"

namespace
{

constexpr const char* CLIENT_NAME = "AI articulation (workflowJobs)";
constexpr const char* RESULT_EXTENSION = ".json";

WebServices::WorkflowJobs::Service sArticulationService( const int timeoutMs )
{
    return {
        .url = WebServices::getEnvironment().webApiUrl + "/articulation", .name = CLIENT_NAME, .timeoutMs = timeoutMs };
}

bool sIsResult( const std::string& name )
{
    return std::filesystem::path( name ).extension() == RESULT_EXTENSION;
}

std::optional<std::string> sJawRole( const JawType jawType )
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

MR::Expected<MR::AffineXf3f> sParseTransform( const Json::Value& report )
{
    const std::string status = report["status"].isString() ? report["status"].asString() : std::string{};
    if ( status != "ok" )
    {
        const std::string error = report["error"].isString() ? report["error"].asString() : "unknown error";
        return MR::unexpected( fmt::format( "{}: the service reported a failed run: {}", CLIENT_NAME, error ) );
    }

    const auto& matrix = report["transform"]["matrix"];
    if ( !matrix.isArray() || matrix.size() != 3 )
        return MR::unexpected( fmt::format( "{}: the result carries no 3x4 transform matrix", CLIENT_NAME ) );

    MR::AffineXf3f xf;
    for ( int r = 0; r < 3; ++r )
    {
        const auto& row = matrix[r];
        if ( !row.isArray() || row.size() != 4 )
            return MR::unexpected( fmt::format( "{}: the result carries no 3x4 transform matrix", CLIENT_NAME ) );
        for ( int c = 0; c < 3; ++c )
            xf.A[r][c] = row[c].asFloat();
        xf.b[r] = row[3].asFloat();
    }

    const auto& network = report["network"];
    if ( network.isObject() && network["asked"].isBool() && !network["asked"].asBool() )
        Logs::warn(
            "{}: the articulation network was not asked; the answer is the coarse alignment only", CLIENT_NAME );

    return xf;
}

} // namespace

namespace WebServices
{

const WorkflowArticulationParams& getWorkflowArticulationParams()
{
    return MLHelpers::getConfig<WorkflowArticulationParams, "technical.WebServices.WorkflowArticulation">();
}

ArticulationApiWorkflow::ArticulationApiWorkflow(
    const WebJobsParams& params, const WorkflowArticulationParams& workflowParams )
  : service_( sArticulationService( params.timeout ) ), pollTimeout_( workflowParams.pollTimeout ),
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

    Json::Value body;
    body["caseCode"] = *caseCode;
    body["files"] = Json::Value( Json::arrayValue );
    for ( const auto& scan : scans )
    {
        const auto role = sJawRole( scan.jawType );
        if ( !role )
            return MR::unexpected( fmt::format( "{}: scan '{}' has no jaw type", CLIENT_NAME, scan.filename ) );

        Json::Value file;
        file["name"] = scan.filename;
        file["role"] = *role;
        if ( scan.occlusalDir )
            file["occlusalDirection"] = serializeVector3f( *scan.occlusalDir );
        body["files"].append( file );
    }
    body["referenceId"] = referenceId;

    const auto created = WorkflowJobs::createJob( service_, body );
    if ( !created )
        return MR::unexpected( created.error() );
    jobId_ = created->id;

    for ( const auto& scan : scans )
    {
        uploadUrls_.push_back( created->uploadUrl( scan.filename ) );
        if ( uploadUrls_.back().empty() )
            return MR::unexpected(
                fmt::format( "{}: job {} answer misses upload url for '{}'", CLIENT_NAME, jobId_, scan.filename ) );
    }
    return {};
}

MR::Expected<void> ArticulationApiWorkflow::uploadScan( const size_t scanIndex, std::istream& scanData )
{
    if ( scanIndex >= uploadUrls_.size() )
        return MR::unexpected( fmt::format( "{}: no upload url for scan {}", CLIENT_NAME, scanIndex ) );
    return WorkflowJobs::uploadStream( scanData, uploadUrls_[scanIndex] );
}

MR::Expected<void> ArticulationApiWorkflow::startJob()
{
    Json::Value body;
    if ( !articulationModelId_.empty() )
        body["articulationModelId"] = articulationModelId_;
    if ( !occlusalModelId_.empty() )
        body["occlusalModelId"] = occlusalModelId_;
    body["metadata"]["postprocess"] = postprocess_;
    return WorkflowJobs::startJob( service_, jobId_, body );
}

MR::Expected<IArticulationApiClient::StatusInfo> ArticulationApiWorkflow::fetchStatus()
{
    const auto job = WorkflowJobs::getJob( service_, jobId_ );
    if ( !job )
        return MR::unexpected( job.error() );

    StatusInfo out;
    out.status = job->status;
    if ( job->status == WorkflowJobs::Status::Failed )
    {
        out.error = job->error;
        Logs::error( "{}: job {} failed: {}", CLIENT_NAME, jobId_, out.error );
    }
    else if ( job->status == WorkflowJobs::Status::Completed )
    {
        for ( const auto& file : job->output )
            Logs::info( "{}: job {} output: {}", CLIENT_NAME, jobId_, file.name );
        outputs_ = job->output;
    }
    return out;
}

MR::Expected<MR::AffineXf3f> ArticulationApiWorkflow::downloadUpperJawWorldMotion()
{
    const auto* result = WorkflowJobs::findOutput( outputs_, sIsResult );
    if ( !result )
        return MR::unexpected( fmt::format( "{}: job {} has no {} result", CLIENT_NAME, jobId_, RESULT_EXTENSION ) );

    std::stringstream resultStream( std::ios::in | std::ios::out );
    if ( auto res = WorkflowJobs::downloadToStream( result->downloadUrl, resultStream, service_.timeoutMs ); !res )
        return MR::unexpected( res.error() );

    if ( downloadDebugArtifacts_ )
    {
        const auto folder = WorkflowJobs::debugFolder( "SmileInspectorArticulation", jobId_ );
        std::ofstream reportFile( folder / std::filesystem::path( result->name ).filename(), std::ios::binary );
        reportFile << resultStream.str();
        if ( reportFile.good() )
            debugArtifactsFolder_ = folder;
        if ( WorkflowJobs::saveDebugOutputs( service_, outputs_, result, folder ) )
            debugArtifactsFolder_ = folder;
    }

    auto jsonRes = MR::deserializeJsonValue( resultStream.str() );
    if ( !jsonRes )
        return MR::unexpected( fmt::format( "{}: cannot parse file with job result", CLIENT_NAME ) );
    Logs::Sensitive::info( "Articulation report: {}", jsonRes->toStyledString() );

    return sParseTransform( jsonRes.value() );
}

MR::Expected<std::vector<WorkflowJobs::ModelInfo>> ArticulationApiWorkflow::listModels()
{
    return WorkflowJobs::listModels( sArticulationService( getWebJobsParams().timeout ) );
}

} // namespace WebServices
