#pragma once

#include "../exports.h"

#include "MRMesh/MRExpected.h"

#include <json/value.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <string>
#include <vector>

namespace WebServices
{

// Waits @p duration in slices of @p slice, so cancel is not waited out; false once @p keepGoing says canceled
DATAMODELUTILS_API bool waitCancelable(
    const std::chrono::milliseconds duration, const std::chrono::milliseconds slice,
    const std::function<bool()>& keepGoing );

} // namespace WebServices

// Job of workflow-jobs-service: created with its files, files uploaded by signed urls, started, polled to its end,
// outputs downloaded. Client keeps its endpoint, bodies of create and start, and what it reads from outputs
namespace WebServices::WorkflowJobs
{

enum class Status
{
    Created,
    Started,
    Completed,
    Failed
};

struct OutputFile
{
    std::string name;
    std::string downloadUrl; // signed, valid limited time; empty when file can no longer be read
};

struct Job
{
    std::string id;
    Status status = Status::Created;
    std::string error; // why job Failed
    std::vector<OutputFile> output; // filled once Completed
};

struct UploadUrl
{
    std::string name; // as create body named file
    std::string url;
};

struct CreatedJob
{
    std::string id;
    std::vector<UploadUrl> uploads; // none for file service already holds

    // Url @p name is uploaded to, empty when answer gave none
    std::string uploadUrl( const std::string& name ) const
    {
        for ( const auto& upload : uploads )
            if ( upload.name == name )
                return upload.url;
        return {};
    }
};

struct ModelInfo
{
    std::string id;
    std::string type;
    std::string name;
    bool deprecated = false;
    bool isDefault = false;
};

// Jobs of one service
struct Service
{
    std::string url; // endpoint of jobs, <webApiUrl>/segmentation
    std::string name; // names jobs in log and errors
    int timeoutMs = 60000; // of one request
};

struct WaitParams
{
    std::chrono::milliseconds timeout{};
    std::chrono::milliseconds pollInterval{};
    std::chrono::milliseconds cancelSlice{};
};

// Answers read without network: every field checked for its type before read, unknown status is error
DATAMODELUTILS_API MR::Expected<CreatedJob> parseCreatedJob( const Json::Value& answer );
DATAMODELUTILS_API MR::Expected<Job> parseJob( const Json::Value& answer );
DATAMODELUTILS_API MR::Expected<std::vector<ModelInfo>> parseModels( const Json::Value& answer );

// Requests waited for on spot, with token of session.
// @p idempotencyKey empty - none sent; start always sends job id as key, so start repeated is replayed, not refused
DATAMODELUTILS_API MR::Expected<CreatedJob> createJob(
    const Service& service, const Json::Value& body, const std::string& idempotencyKey = {} );
DATAMODELUTILS_API MR::Expected<void> startJob(
    const Service& service, const std::string& jobId, const Json::Value& body );
DATAMODELUTILS_API MR::Expected<Job> getJob( const Service& service, const std::string& jobId );
DATAMODELUTILS_API MR::Expected<std::vector<ModelInfo>> listModels( const Service& service );

// Polls job until Completed; Failed, error of request and timeout are errors, cancel - MR::stringOperationCanceled()
DATAMODELUTILS_API MR::Expected<Job> waitForJob(
    const Service& service, const std::string& jobId, const WaitParams& params,
    const std::function<bool()>& keepGoing );

// First output @p isWanted takes that can still be downloaded; nullptr when none
DATAMODELUTILS_API const OutputFile* findOutput(
    const std::vector<OutputFile>& output, const std::function<bool( const std::string& name )>& isWanted );

DATAMODELUTILS_API MR::Expected<void> uploadStream( std::istream& data, const std::string& url );
DATAMODELUTILS_API MR::Expected<void> downloadToStream( const std::string& url, std::ostream& output, int timeoutMs );

// Temporary folder <prefix>_<jobId> for debug outputs of job, created
DATAMODELUTILS_API std::filesystem::path debugFolder( const std::string& prefix, const std::string& jobId );
// Downloads outputs but @p skip into @p folder; true if at least one saved
DATAMODELUTILS_API bool saveDebugOutputs(
    const Service& service, const std::vector<OutputFile>& output, const OutputFile* skip,
    const std::filesystem::path& folder );

} // namespace WebServices::WorkflowJobs
