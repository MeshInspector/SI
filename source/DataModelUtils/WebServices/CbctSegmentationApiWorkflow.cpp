#include "CbctSegmentationApiWorkflow.h"

#include "WebSettings.h"

namespace
{

WebServices::WorkflowJobs::Service sCbctSegmentationService( const int timeoutMs )
{
    return {
        .url = WebServices::getEnvironment().webApiUrl + "/cbct-segmentation",
        .name = "AI CBCT segmentation (workflowJobs)",
        .timeoutMs = timeoutMs };
}

} // namespace

namespace WebServices::CbctSegmentationWorkflow
{

MR::Expected<std::string> createJob(
    const std::string& caseCode, const std::string& archivePath, const std::string& referenceId,
    const std::string& idempotencyKey, const int timeoutMs )
{
    Json::Value body;
    body["caseCode"] = caseCode;
    body["referenceId"] = referenceId;
    Json::Value archive;
    archive["path"] = archivePath;
    body["files"].append( archive );

    auto created = WorkflowJobs::createJob( sCbctSegmentationService( timeoutMs ), body, idempotencyKey );
    if ( !created )
        return MR::unexpected( created.error() );
    return std::move( created->id );
}

MR::Expected<void> startJob( const std::string& jobId, const std::string& referenceId, const int timeoutMs )
{
    Json::Value body;
    body["referenceId"] = referenceId;
    return WorkflowJobs::startJob( sCbctSegmentationService( timeoutMs ), jobId, body );
}

MR::Expected<WorkflowJobs::Job> getJob( const std::string& jobId, const int timeoutMs )
{
    return WorkflowJobs::getJob( sCbctSegmentationService( timeoutMs ), jobId );
}

} // namespace WebServices::CbctSegmentationWorkflow
