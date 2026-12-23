#include "SegmentationApiWorkflow.h"

namespace
{

constexpr const char* RESULT_EXTENSION = ".bin";

WebServices::WorkflowJobs::Service sSegmentationService( const int timeoutMs )
{
    return {
        .url = WebServices::getEnvironment().webApiUrl + "/segmentation",
        .name = "Auto segmentation (workflowJobs)",
        .timeoutMs = timeoutMs };
}

bool sIsResult( const std::string& name )
{
    return std::filesystem::path( name ).extension() == RESULT_EXTENSION;
}

} // namespace

namespace WebServices
{

const WorkflowSegmentationParams& getWorkflowSegmentationParams()
{
    return MLHelpers::getConfig<WorkflowSegmentationParams, "technical.WebServices.WorkflowSegmentation">();
}

SegmentationApiWorkflow::SegmentationApiWorkflow(
    const WebJobsParams& params, const WorkflowSegmentationParams& workflowParams )
  : service_( sSegmentationService( params.timeout ) ), method_( workflowParams.method ),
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
        if ( scan.jawType == JawType::Lower || scan.jawType == JawType::Upper )
            job.metadata["jawType"] = toString( scan.jawType );

        Json::Value body;
        body["caseCode"] = *caseCode;
        Json::Value scanFile;
        scanFile["name"] = scan.filename;
        body["files"].append( scanFile );
        body["referenceId"] = referenceId;
        if ( scan.occlusalDir )
            body["occlusal"] = serializeVector3f( *scan.occlusalDir );

        const auto created = WorkflowJobs::createJob( service_, body );
        if ( !created )
            return MR::unexpected( created.error() );
        job.id = created->id;
        job.scanUploadUrl = created->uploadUrl( scan.filename );
        if ( job.scanUploadUrl.empty() )
            return MR::unexpected( fmt::format( "{}: job {} answer misses upload url", service_.name, job.id ) );
        jobs_.push_back( std::move( job ) );
    }
    return {};
}

MR::Expected<void> SegmentationApiWorkflow::uploadScan( const size_t scanIndex, std::istream& scanData )
{
    if ( scanIndex >= jobs_.size() )
        return MR::unexpected( fmt::format( "{}: no job for scan {}", service_.name, scanIndex ) );
    return WorkflowJobs::uploadStream( scanData, jobs_[scanIndex].scanUploadUrl );
}

MR::Expected<void> SegmentationApiWorkflow::startJobs( const StartParams& )
{
    for ( const auto& job : jobs_ )
    {
        Json::Value body;
        if ( !occlusalModelId_.empty() )
            body["occlusalModelId"] = occlusalModelId_;
        if ( !cylindricalModelId_.empty() )
            body["cylindricalModelId"] = cylindricalModelId_;
        body["metadata"] = job.metadata;
        if ( auto res = WorkflowJobs::startJob( service_, job.id, body ); !res )
            return MR::unexpected( res.error() );
    }
    return {};
}

MR::Expected<ISegmentationApiClient::StatusInfo> SegmentationApiWorkflow::fetchStatus()
{
    StatusInfo out;
    out.status = WorkflowJobs::Status::Completed;

    for ( auto& job : jobs_ )
    {
        if ( job.completed )
            continue;

        const auto state = WorkflowJobs::getJob( service_, job.id );
        if ( !state )
            return MR::unexpected( state.error() );

        if ( state->status == WorkflowJobs::Status::Failed )
        {
            out.status = WorkflowJobs::Status::Failed;
            out.error = state->error;
            Logs::error( "{}: job {} failed: {}", service_.name, job.id, out.error );
            return out;
        }
        if ( state->status == WorkflowJobs::Status::Completed )
        {
            for ( const auto& file : state->output )
                Logs::info( "{}: job {} output: {}", service_.name, job.id, file.name );
            job.outputs = state->output;
            job.completed = true;
            continue;
        }
        out.status = state->status;
    }
    return out;
}

MR::Expected<ISegmentationApiClient::ResultFile> SegmentationApiWorkflow::downloadResult(
    const size_t scanIndex, std::ostream& output )
{
    if ( scanIndex >= jobs_.size() )
        return MR::unexpected( fmt::format( "{}: no job for scan {}", service_.name, scanIndex ) );
    const auto& job = jobs_[scanIndex];

    const auto* result = WorkflowJobs::findOutput( job.outputs, sIsResult );
    if ( !result )
        return MR::unexpected( fmt::format( "{}: job {} has no {} result", service_.name, job.id, RESULT_EXTENSION ) );

    if ( auto res = WorkflowJobs::downloadToStream( result->downloadUrl, output, service_.timeoutMs ); !res )
        return MR::unexpected( res.error() );

    if ( downloadDebugArtifacts_ )
    {
        const auto folder = WorkflowJobs::debugFolder( "SmileInspectorSegmentation", job.id );
        if ( WorkflowJobs::saveDebugOutputs( service_, job.outputs, result, folder ) )
            debugArtifactsFolder_ = folder;
    }

    return ResultFile{ std::filesystem::path( result->name ).filename().string() };
}

MR::Expected<std::vector<WorkflowJobs::ModelInfo>> SegmentationApiWorkflow::listModels()
{
    return WorkflowJobs::listModels( sSegmentationService( getWebJobsParams().timeout ) );
}

} // namespace WebServices
