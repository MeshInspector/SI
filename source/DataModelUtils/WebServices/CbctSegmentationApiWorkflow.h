#pragma once

#include "../exports.h"

#include "MRMesh/MRExpected.h"

// AI CBCT segmentation through workflow-jobs-service, which calls DentalMesh and writes the results into the case
namespace WebServices::CbctSegmentationWorkflow
{

struct OutputFile
{
    std::string name; // the file's path in the case
    std::string downloadUrl; // valid 15 minutes; empty when the file can no longer be read
};

struct Job
{
    std::string id;
    std::string status; // Created, Started, Completed or Failed
    std::string error; // why the job is Failed
    std::vector<OutputFile> output; // filled once Completed
};

// Registers a job for the archive at archivePath in the case, or returns the job held for referenceId.
DATAMODELUTILS_API MR::Expected<std::string> createJob(
    const std::string& caseCode, const std::string& archivePath, const std::string& referenceId,
    const std::string& idempotencyKey, int timeoutMs );

// Submits the job to the segmentation with the service's default parameters.
DATAMODELUTILS_API MR::Expected<void> startJob(
    const std::string& jobId, const std::string& referenceId, int timeoutMs );

DATAMODELUTILS_API MR::Expected<Job> getJob( const std::string& jobId, int timeoutMs );

} // namespace WebServices::CbctSegmentationWorkflow
