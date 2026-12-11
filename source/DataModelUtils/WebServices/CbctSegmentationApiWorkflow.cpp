#include "CbctSegmentationApiWorkflow.h"

#include "WebApi.h"
#include "WebSettings.h"

#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRSerializer.h"

namespace WebServices::CbctSegmentationWorkflow
{
namespace
{

const std::string clientName = "AI CBCT segmentation (workflowJobs)";

std::string cbctSegmentationEndpoint()
{
    return getEnvironment().webApiUrl + "/cbct-segmentation";
}

} // namespace

MR::Expected<std::string> createJob(
    const std::string& caseCode, const std::string& archivePath, const std::string& referenceId,
    const std::string& idempotencyKey, int timeoutMs )
{
    Json::Value reqBody;
    reqBody["caseCode"] = caseCode;
    reqBody["referenceId"] = referenceId;
    Json::Value archive;
    archive["path"] = archivePath;
    reqBody["files"].append( archive );

    auto req =
        makeAuthorizedRequest( cbctSegmentationEndpoint(), timeoutMs, { { "Idempotency-Key", idempotencyKey } } );
    req.request.setBody( serializeJson( reqBody ) );
    Logs::Sensitive::info( "Request: createJob(): {}", reqBody.toStyledString() );

    const auto resp = req.post();
    Logs::Sensitive::info( "Response: createJob(): {}", resp.toStyledString() );

    // the service answers 201, its published spec says 200
    if ( auto res = parseResponseWithRequiredCodes( resp, { 200, 201 } ); !res )
        return MR::unexpected( fmt::format( "Can't create CBCT segmentation job: {}", res.error() ) );
    const auto payload = MR::deserializeJsonValue( resp["text"].asString() );
    if ( !payload )
        return MR::unexpected( fmt::format( "Can't create CBCT segmentation job: {}", payload.error() ) );
    if ( !( *payload )["id"].isString() )
        return MR::unexpected( std::string( "Can't create CBCT segmentation job because 'id' field does not exist" ) );

    const std::string jobId = ( *payload )["id"].asString();
    Logs::info( "{}: job created; id: {}, archive: {}", clientName, jobId, archivePath );
    return jobId;
}

MR::Expected<void> startJob( const std::string& jobId, const std::string& referenceId, int timeoutMs )
{
    Json::Value reqBody;
    reqBody["referenceId"] = referenceId;

    auto req = makeAuthorizedRequest(
        cbctSegmentationEndpoint() + "/" + jobId + "/start", timeoutMs, { { "Idempotency-Key", jobId } } );
    req.request.setBody( serializeJson( reqBody ) );
    Logs::Sensitive::info( "Request: startJob(): {}", reqBody.toStyledString() );

    const auto resp = req.post();
    Logs::Sensitive::info( "Response: startJob(): {}", resp.toStyledString() );

    if ( auto res = parseResponseWithRequiredCode( resp ); !res )
        return MR::unexpected( fmt::format( "Can't start CBCT segmentation job {}: {}", jobId, res.error() ) );

    Logs::info( "{}: job {} started", clientName, jobId );
    return {};
}

MR::Expected<Job> getJob( const std::string& jobId, int timeoutMs )
{
    auto req = makeAuthorizedRequest( cbctSegmentationEndpoint() + "/" + jobId, timeoutMs );
    const auto resp = req.get();
    Logs::Sensitive::info( "Response: getJob(): {}", resp.toStyledString() );

    const auto respRes = parseResponsePayloadWithRequiredCode( resp );
    if ( !respRes )
        return MR::unexpected(
            fmt::format( "CBCT segmentation job {} check status error: {}", jobId, respRes.error() ) );

    const auto& respText = respRes.value();
    Job job;
    job.id = jobId;
    job.status = respText["status"].asString();
    if ( respText["error"].isString() )
        job.error = respText["error"].asString();
    for ( const auto& output : respText["output"] )
    {
        OutputFile file;
        if ( output["name"].isString() )
            file.name = output["name"].asString();
        if ( output["downloadUrl"].isString() )
            file.downloadUrl = output["downloadUrl"].asString();
        job.output.push_back( std::move( file ) );
    }
    return job;
}

} // namespace WebServices::CbctSegmentationWorkflow
