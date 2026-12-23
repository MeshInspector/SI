#pragma once

#include "../exports.h"

#include "WorkflowJobs.h"

#include "MRMesh/MRExpected.h"

// AI CBCT segmentation through workflow-jobs-service, which calls DentalMesh and writes the results into the case
namespace WebServices::CbctSegmentationWorkflow
{

// Registers a job for the archive at archivePath in the case, or returns the job held for referenceId.
DATAMODELUTILS_API MR::Expected<std::string> createJob(
    const std::string& caseCode, const std::string& archivePath, const std::string& referenceId,
    const std::string& idempotencyKey, const int timeoutMs );

// Submits the job to the segmentation with the service's default parameters.
DATAMODELUTILS_API MR::Expected<void> startJob(
    const std::string& jobId, const std::string& referenceId, const int timeoutMs );

// Job as service holds it; output filled once Completed, its downloadUrl valid 15 minutes
DATAMODELUTILS_API MR::Expected<WorkflowJobs::Job> getJob( const std::string& jobId, const int timeoutMs );

} // namespace WebServices::CbctSegmentationWorkflow
