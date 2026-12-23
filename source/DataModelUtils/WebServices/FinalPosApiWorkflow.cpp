#include "FinalPosApiWorkflow.h"

#include "CMSCommunication.h"
#include "WorkflowJobs.h"

#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <fmt/format.h>

namespace
{

constexpr const char* JOB_ARCHIVE_NAME = "final-position-request.zip";
constexpr const char* JOB_RESULT_NAME = "output.json";

Json::Value sStartBody( const WebServices::FinalPosJob& job )
{
    Json::Value body( Json::objectValue );
    if ( !job.modelId.empty() )
        body["modelId"] = job.modelId;
    Json::Value lockedTeeth( Json::arrayValue );
    for ( const int tooth : job.lockedTeeth )
        lockedTeeth.append( tooth );
    body["lockedTeeth"] = std::move( lockedTeeth );
    return body;
}

bool sIsResult( const std::string& name )
{
    return name.ends_with( JOB_RESULT_NAME );
}

} // namespace

namespace WebServices
{

MR::Expected<Json::Value> runFinalPosJob( const FinalPosJob& job, const std::function<bool()>& keepGoing )
{
    if ( !keepGoing() )
        return MR::unexpectedOperationCanceled();

    const WorkflowJobs::Service service{
        .url = job.jobsUrl, .name = "AI Final Position", .timeoutMs = job.httpTimeoutMs };
    Json::Value file( Json::objectValue );
    file["name"] = JOB_ARCHIVE_NAME;
    Json::Value body( Json::objectValue );
    body["caseCode"] = job.caseCode;
    body["files"].append( std::move( file ) );
    const auto created = WorkflowJobs::createJob( service, body );
    if ( !created )
        return MR::unexpected( created.error() );
    const std::string& jobId = created->id;
    // only file of job: its url whatever name answer gives it
    const std::string uploadUrl =
        created->uploads.size() == 1 ? created->uploads.front().url : created->uploadUrl( JOB_ARCHIVE_NAME );
    if ( uploadUrl.empty() )
        return MR::unexpected( fmt::format( "AI Final Position: job {} was created without upload url.", jobId ) );

    if ( const auto uploaded = uploadFile( job.archive, uploadUrl ); !uploaded )
        return MR::unexpected(
            fmt::format( "AI Final Position: failed to upload archive of job {}: {}", jobId, uploaded.error() ) );
    if ( const auto started = WorkflowJobs::startJob( service, jobId, sStartBody( job ) ); !started )
        return MR::unexpected( started.error() );

    const WorkflowJobs::WaitParams wait{
        .timeout = job.jobTimeout, .pollInterval = job.pollInterval, .cancelSlice = job.cancelPollInterval };
    const auto completed = WorkflowJobs::waitForJob( service, jobId, wait, keepGoing );
    if ( !completed )
        return MR::unexpected( completed.error() );
    const auto* result = WorkflowJobs::findOutput( completed->output, sIsResult );
    if ( !result )
        return MR::unexpected(
            fmt::format( "AI Final Position: job {} completed without {}.", jobId, JOB_RESULT_NAME ) );

    const auto tempFolder = MR::UniqueTemporaryFolder();
    const std::filesystem::path resultPath = std::filesystem::path( tempFolder ) / JOB_RESULT_NAME;
    if ( const auto downloaded = downloadFile( result->downloadUrl, resultPath, {}, {}, job.httpTimeoutMs );
         !downloaded )
        return MR::unexpected(
            fmt::format(
                "AI Final Position: failed to download {} of job {}: {}", JOB_RESULT_NAME, jobId,
                downloaded.error() ) );

    auto parsed = MR::deserializeJsonValue( resultPath );
    if ( !parsed )
        return MR::unexpected(
            fmt::format( "AI Final Position: {} of job {} is not json: {}", JOB_RESULT_NAME, jobId, parsed.error() ) );
    Logs::Sensitive::info( "AI Final Position: {} of job {}: {}", JOB_RESULT_NAME, jobId, parsed->toStyledString() );
    return std::move( *parsed );
}

} // namespace WebServices
