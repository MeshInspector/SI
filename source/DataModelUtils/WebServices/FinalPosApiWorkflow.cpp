#include "FinalPosApiWorkflow.h"

#include "CMSCommunication.h"
#include "WebApi.h"
#include "WebSettings.h"

#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <fmt/format.h>
#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <thread>

namespace
{

constexpr const char* JOB_ARCHIVE_NAME = "final-position-request.zip";
constexpr const char* JOB_RESULT_NAME = "output.json";

enum class JobStatus
{
    Created,
    Started,
    Completed,
    Failed
};

// New job: its id and url its archive is uploaded to
struct CreatedJob
{
    std::string id;
    std::string uploadUrl;
};

std::string sStringField( const Json::Value& node, const char* key )
{
    return node.isObject() && node[key].isString() ? node[key].asString() : std::string{};
}

MR::Expected<CreatedJob> sCreateJob( const WebServices::FinalPosJob& job )
{
    Json::Value file( Json::objectValue );
    file["name"] = JOB_ARCHIVE_NAME;
    Json::Value body( Json::objectValue );
    body["caseCode"] = job.caseCode;
    body["files"].append( std::move( file ) );

    auto req = WebServices::makeAuthorizedRequest( job.jobsUrl, job.httpTimeoutMs );
    req.request.setBody( WebServices::serializeJson( body ) );
    req.request.setLogName( "AI Final Position job create" );
    const auto created = WebServices::parseResponsePayloadWithRequiredCode( req.post(), 201 );
    if ( !created )
        return MR::unexpected( fmt::format( "AI Final Position: failed to create job: {}", created.error() ) );

    const Json::Value& files = ( *created )["files"];
    CreatedJob result{ .id = sStringField( *created, "id" ) };
    if ( files.isArray() && files.size() == 1 )
        result.uploadUrl = sStringField( files[0], "uploadUrl" );
    if ( result.id.empty() || result.uploadUrl.empty() )
        return MR::unexpected( std::string( "AI Final Position: job was created without id or upload url." ) );
    return result;
}

MR::Expected<void> sStartJob( const WebServices::FinalPosJob& job, const std::string& jobId )
{
    Json::Value body( Json::objectValue );
    if ( !job.modelId.empty() )
        body["modelId"] = job.modelId;
    Json::Value lockedTeeth( Json::arrayValue );
    for ( const int tooth : job.lockedTeeth )
        lockedTeeth.append( tooth );
    body["lockedTeeth"] = std::move( lockedTeeth );

    // job id as key: start sent again after lost answer is replayed instead of refused
    auto req = WebServices::makeAuthorizedRequest(
        job.jobsUrl + "/" + jobId + "/start", job.httpTimeoutMs, { { "Idempotency-Key", jobId } } );
    req.request.setBody( WebServices::serializeJson( body ) );
    req.request.setLogName( "AI Final Position job start" );
    Logs::Sensitive::info( "AI Final Position: start of job {}: {}", jobId, body.toStyledString() );
    if ( const auto started = WebServices::parseResponseWithRequiredCode( req.post() ); !started )
        return MR::unexpected( fmt::format( "AI Final Position: failed to start job {}: {}", jobId, started.error() ) );
    return {};
}

// Url of output.json once job is Completed; error when it failed, has unknown status or did not end within jobTimeout
MR::Expected<std::string> sWaitJobResult(
    const WebServices::FinalPosJob& job, const std::string& jobId, const std::function<bool()>& keepGoing )
{
    const auto deadline = std::chrono::steady_clock::now() + job.jobTimeout;
    for ( ;; )
    {
        if ( !keepGoing() )
            return MR::unexpectedOperationCanceled();

        auto req = WebServices::makeAuthorizedRequest( job.jobsUrl + "/" + jobId, job.httpTimeoutMs );
        req.request.setLogName( "AI Final Position job read" );
        const auto answer = WebServices::parseResponsePayloadWithRequiredCode( req.get() );
        if ( !answer )
            return MR::unexpected(
                fmt::format( "AI Final Position: failed to read job {}: {}", jobId, answer.error() ) );

        const std::string statusText = sStringField( *answer, "status" );
        const auto status = magic_enum::enum_cast<JobStatus>( statusText );
        if ( !status )
            return MR::unexpected(
                fmt::format( "AI Final Position: job {} has unknown status '{}'.", jobId, statusText ) );
        if ( *status == JobStatus::Failed )
            return MR::unexpected(
                fmt::format( "AI Final Position: job {} failed: {}", jobId, sStringField( *answer, "error" ) ) );
        if ( *status == JobStatus::Completed )
        {
            for ( const auto& output : ( *answer )["output"] )
            {
                const std::string downloadUrl = sStringField( output, "downloadUrl" );
                if ( sStringField( output, "name" ).ends_with( JOB_RESULT_NAME ) && !downloadUrl.empty() )
                    return downloadUrl;
            }
            return MR::unexpected(
                fmt::format( "AI Final Position: job {} completed without {}.", jobId, JOB_RESULT_NAME ) );
        }

        if ( std::chrono::steady_clock::now() >= deadline )
            return MR::unexpected(
                fmt::format(
                    "AI Final Position: job {} is still {} after {} ms; try again later.", jobId, statusText,
                    job.jobTimeout.count() ) );
        if ( !WebServices::waitCancelable( job.pollInterval, job.cancelPollInterval, keepGoing ) )
            return MR::unexpectedOperationCanceled();
    }
}

} // namespace

namespace WebServices
{

MR::Expected<Json::Value> runFinalPosJob( const FinalPosJob& job, const std::function<bool()>& keepGoing )
{
    if ( !keepGoing() )
        return MR::unexpectedOperationCanceled();

    const auto created = sCreateJob( job );
    if ( !created )
        return MR::unexpected( created.error() );
    const std::string& jobId = created->id;
    Logs::info( "AI Final Position: job {} created.", jobId );

    if ( const auto uploaded = uploadFile( job.archive, created->uploadUrl ); !uploaded )
        return MR::unexpected(
            fmt::format( "AI Final Position: failed to upload archive of job {}: {}", jobId, uploaded.error() ) );
    if ( const auto started = sStartJob( job, jobId ); !started )
        return MR::unexpected( started.error() );

    const auto resultUrl = sWaitJobResult( job, jobId, keepGoing );
    if ( !resultUrl )
        return MR::unexpected( resultUrl.error() );

    const auto tempFolder = MR::UniqueTemporaryFolder();
    const std::filesystem::path resultPath = std::filesystem::path( tempFolder ) / JOB_RESULT_NAME;
    if ( const auto downloaded = downloadFile( *resultUrl, resultPath, {}, {}, job.httpTimeoutMs ); !downloaded )
        return MR::unexpected(
            fmt::format(
                "AI Final Position: failed to download {} of job {}: {}", JOB_RESULT_NAME, jobId,
                downloaded.error() ) );

    auto result = MR::deserializeJsonValue( resultPath );
    if ( !result )
        return MR::unexpected(
            fmt::format( "AI Final Position: {} of job {} is not json: {}", JOB_RESULT_NAME, jobId, result.error() ) );
    Logs::Sensitive::info( "AI Final Position: {} of job {}: {}", JOB_RESULT_NAME, jobId, result->toStyledString() );
    return std::move( *result );
}

bool waitCancelable(
    const std::chrono::milliseconds duration, const std::chrono::milliseconds slice,
    const std::function<bool()>& keepGoing )
{
    const auto sleepUntil = std::chrono::steady_clock::now() + duration;
    while ( std::chrono::steady_clock::now() < sleepUntil )
    {
        if ( !keepGoing() )
            return false;
        std::this_thread::sleep_for(
            std::min<std::chrono::milliseconds>(
                slice,
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    sleepUntil - std::chrono::steady_clock::now() ) ) );
    }
    return true;
}

} // namespace WebServices
