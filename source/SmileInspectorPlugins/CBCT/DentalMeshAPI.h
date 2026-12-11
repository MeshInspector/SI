#pragma once

// API wrappers for https://dentalmesh.ai/
namespace DMAPI
{

// Service environment: Prod = https://api.dentalmesh.ai, Test = https://test-api.dentalmesh.ai.
enum class Environment
{
    Prod,
    Test,
};
// Select the active environment (built-in default is Prod).
void setEnvironment( Environment env );

// Override the active environment's endpoint. Used only if non-empty; pass an empty string to revert to the default.
void setBaseUrl( const std::string& url );

// The next request asks the key of the configuration service again; a request already asking it caches nothing
void forgetApiKey();

// Timeout applied to every request of this API. Ignored if not positive.
void setRequestTimeoutSeconds( int seconds );

// Timeout of the status requests only; keep it short - a synchronous request cannot be interrupted,
// and application shutdown waits for the status polling task to return. Ignored if not positive.
void setStatusRequestTimeoutSeconds( int seconds );

MR::Expected<bool> authTokenCheck();

struct TaskStatus
{
    std::string task;
    std::string status;
};
MR::Expected<std::vector<TaskStatus>> queryActiveTasks();
MR::Expected<int> getQueueLength();

struct MetadataParams
{
    // so far empty, using following defaults

    // metadata" : {
    //    "no_airway" : false,
    //    "no_combined_teeth" : false,
    //    "no_mandible_nerve" : false
    //,
};

Json::Value metadataToJson( const MetadataParams& params );

std::string makeSHA256FromJson( const Json::Value& root );

std::string makeTaskUid( const std::string& cbctHash, const std::string& metadataHash );

MR::Expected<std::string> submitCBCTTask(
    const std::string& cbctDataUrl, const std::string& cbctDataHash, const Json::Value& metadataJson );

struct TaskStatusFull
{
    /*
                {
                  "status": "string",
                  "inference_progress": "string",
                  "enqueued_at": "string",
                  "processed_at": "string",
                  "completed_at": "string",
                  "stl_url": "string",
                  "stl_viewer_url": "string",
                  "error_description": "string"
                }
        */
    std::string status;
    std::string inference_progress;
    std::string enqueued_at;
    std::string processed_at;
    std::string completed_at;
    std::string stl_url;
    std::string stl_viewer_url;
    std::string error_description;
};
// Whether a task with this uid exists: true = HTTP 200, false = HTTP 404, unexpected = other failure.
MR::Expected<bool> taskExists( const std::string& taskGUID );
MR::Expected<TaskStatusFull> checkTaskStatus( const std::string& taskGUID );
MR::Expected<TaskStatusFull> abortTask( const std::string& taskGUID );

} // namespace DMAPI
