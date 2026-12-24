#include "DentalMeshAPI.h"

#include "DataModelUtils/WebServices/Request.h"
#include "DataModelUtils/WebServices/RequestSending.h"
#include "DataModelUtils/WebServices/ServiceKeys.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "Utils/SensitiveLogger.h"
#include "Utils/sha256utils.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

namespace DMAPI
{

namespace
{

const std::string cProdBaseUrl = "https://api.dentalmesh.ai";
const std::string cTestBaseUrl = "https://test-api.dentalmesh.ai";

Environment gEnvironment = Environment::Prod; // built-in default
std::string gBaseUrlOverride; // if non-empty, overrides the environment's base URL
int gRequestTimeoutMs = 60000; // WebServices::Request defaults to 10 s, too short on slow connections
int gStatusRequestTimeoutMs = 15000; // see setStatusRequestTimeoutSeconds()

struct CachedApiKey
{
    std::string userEmail; // the key is of this user's session only
    std::string apiKey;
};

std::mutex gApiKeyMutex;
std::optional<CachedApiKey> gCachedApiKey;
std::uint64_t gApiKeyGeneration = 0; // raised by forgetApiKey(): an answer asked before it is not cached

const std::string& getBaseUrl()
{
    if ( !gBaseUrlOverride.empty() )
        return gBaseUrlOverride;
    return gEnvironment == Environment::Test ? cTestBaseUrl : cProdBaseUrl;
}

// the answer is cached only while the session that asked it is still the one signed in and no forget came since
void cacheApiKey( const std::string& userEmail, const std::string& apiKey, const std::uint64_t generationAsked )
{
    if ( userEmail.empty() || WebServices::WebAuthorization::instance().signedInEmail() != userEmail )
        return;
    std::lock_guard lock( gApiKeyMutex );
    if ( gApiKeyGeneration == generationAsked )
        gCachedApiKey = CachedApiKey{ userEmail, apiKey };
}

MR::Expected<std::string> getApiKey()
{
    const std::string userEmail = WebServices::WebAuthorization::instance().signedInEmail();
    std::uint64_t generationAsked = 0;
    {
        std::lock_guard lock( gApiKeyMutex );
        if ( gCachedApiKey && !userEmail.empty() && gCachedApiKey->userEmail == userEmail )
            return gCachedApiKey->apiKey;
        generationAsked = gApiKeyGeneration;
    }
    const auto serviceKeys = WebServices::requestServiceKeys();
    if ( !serviceKeys )
        return MR::unexpected( "Cannot get the key of DentalMesh: " + serviceKeys.error() );
    if ( !serviceKeys->dentalMeshApiKey )
        return MR::unexpected(
            std::string(
                "Cannot get the key of DentalMesh: the configuration service gives it only to a user allowed AI CBCT "
                "segmentation" ) );
    cacheApiKey( userEmail, *serviceKeys->dentalMeshApiKey, generationAsked );
    return *serviceKeys->dentalMeshApiKey;
}

MR::Expected<WebServices::Request> sDentalMeshRequest(
    const std::string& path, const WebServices::Request::Method method, const char* logName )
{
    const auto apiKey = getApiKey();
    if ( !apiKey )
        return MR::unexpected( apiKey.error() );
    WebServices::Request req( getBaseUrl() + path );
    req.setMethod( method );
    req.setLogName( logName );
    std::unordered_map<std::string, std::string> headers{ { "accept", "application/json" }, { "token", *apiKey } };
    if ( method == WebServices::Request::Method::Post )
        headers["Content-Type"] = "application/json";
    req.setHeaders( std::move( headers ) );
    return req;
}

} // namespace

void setEnvironment( Environment env )
{
    gEnvironment = env;
}

void setBaseUrl( const std::string& url )
{
    gBaseUrlOverride = url;
}

void forgetApiKey()
{
    std::lock_guard lock( gApiKeyMutex );
    gCachedApiKey.reset();
    ++gApiKeyGeneration;
}

void setRequestTimeoutSeconds( int seconds )
{
    if ( seconds > 0 )
        gRequestTimeoutMs = 1000 * seconds;
}

void setStatusRequestTimeoutSeconds( int seconds )
{
    if ( seconds > 0 )
        gStatusRequestTimeoutMs = 1000 * seconds;
}

static TaskStatusFull sParseProgressData( const Json::Value& root )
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

    static constexpr char STATUS_STR[] = "status";
    static constexpr char INFERENCE_PROGRESS_STR[] = "inference_progress";
    static constexpr char ENQUEUED_AT_STR[] = "enqueued_at";
    static constexpr char PROCESSED_AT_STR[] = "processed_at";
    static constexpr char COMPLETED_AT_STR[] = "completed_at";
    static constexpr char STL_URL_STR[] = "stl_url";
    static constexpr char STL_VIEWER_URL_STR[] = "stl_viewer_url";
    static constexpr char ERROR_DESCRIPTION_STR[] = "error_description";

    // Note:
    // MLHelpers::JsonReflection::deserializeObject<> does not like input fields like
    //   "error_description" : null

    TaskStatusFull taskInfo;
    taskInfo.status = root[STATUS_STR].asString();
    taskInfo.inference_progress = root[INFERENCE_PROGRESS_STR].asString();
    taskInfo.enqueued_at = root[ENQUEUED_AT_STR].asString();
    taskInfo.processed_at = root[PROCESSED_AT_STR].asString();
    taskInfo.completed_at = root[COMPLETED_AT_STR].asString();
    taskInfo.stl_url = root[STL_URL_STR].asString();
    taskInfo.stl_viewer_url = root[STL_VIEWER_URL_STR].asString();
    taskInfo.error_description = root[ERROR_DESCRIPTION_STR].asString();

    Logs::info( "Task status: {}, url:{}, error:{}", taskInfo.status, taskInfo.stl_url, taskInfo.error_description );

    return taskInfo;
}

std::string makeSHA256FromJson( const Json::Value& root )
{
    const std::string metadataStr = root.toStyledString();
    return calculateSHA256( metadataStr.c_str(), metadataStr.size() ).value_or( "NoHash" );
}

std::string makeTaskUid( const std::string& cbctHash, const std::string& metadataHash )
{
    // Service does not take full length of both hashes (64 symbols each).
    std::string metadataHashCopy = metadataHash;
    metadataHashCopy.resize( 48 );
    return cbctHash + "-" + metadataHashCopy;
}

MR::Expected<bool> authTokenCheck()
{
    auto req = sDentalMeshRequest( "/v2/apikey", WebServices::Request::Method::Get, "Dev: Auth" );
    if ( !req )
        return MR::unexpected( req.error() );

    const WebServices::Response resp =
        WebServices::sendRequestAndWait( std::move( *req ), { .timeoutMs = gRequestTimeoutMs } );

    auto mayBePayload = WebServices::parseResponsePayloadWithRequiredCode( resp );
    if ( mayBePayload.has_value() )
    {
        const Json::Value& payload = mayBePayload.value();
        Logs::Sensitive::info( "Received: {}", payload.toStyledString() );
        const char VALID_STR[] = "valid";
        bool status = payload.isMember( VALID_STR ) && payload[VALID_STR].asBool();
        Logs::info( "Token status: {}", status );
        if ( !status )
            forgetApiKey(); // the key may have been rotated on the configuration service
        return status;
    }
    else
    {
        Logs::error( "Error: {}", mayBePayload.error() );
        return MR::unexpected( mayBePayload.error() );
    }
}

MR::Expected<std::vector<TaskStatus>> queryActiveTasks()
{
    auto req = sDentalMeshRequest( "/v2/task", WebServices::Request::Method::Get, "Dev: queryActiveTasksQueue" );
    if ( !req )
        return MR::unexpected( req.error() );

    const WebServices::Response resp =
        WebServices::sendRequestAndWait( std::move( *req ), { .timeoutMs = gRequestTimeoutMs } );

    auto mayBePayload = WebServices::parseResponsePayloadWithRequiredCode( resp );
    if ( mayBePayload.has_value() )
    {
        const Json::Value& payload = mayBePayload.value();
        Logs::Sensitive::info( "Received: {}", payload.toStyledString() );
        std::vector<TaskStatus> tasks;

        for ( const Json::Value& item : payload["tasks"] )
        {
            if ( item.isObject() )
            {
                tasks.emplace_back( item["guid"].asString(), item["status"].asString() );
            }
        }

        return std::move( tasks );
    }
    else
    {
        Logs::error( "Error: {}", mayBePayload.error() );
        return MR::unexpected( mayBePayload.error() );
    }
}

MR::Expected<int> getQueueLength()
{
    auto req = sDentalMeshRequest( "/v2/queue", WebServices::Request::Method::Get, "Dev: queryQueueLength" );
    if ( !req )
        return MR::unexpected( req.error() );

    const WebServices::Response resp =
        WebServices::sendRequestAndWait( std::move( *req ), { .timeoutMs = gRequestTimeoutMs } );

    auto mayBePayload = WebServices::parseResponsePayloadWithRequiredCode( resp );
    if ( mayBePayload.has_value() )
    {
        const Json::Value& payload = mayBePayload.value();
        Logs::Sensitive::info( "Received: {}", payload.toStyledString() );
        const char QUEUE_STR[] = "size";
        int queue = payload[QUEUE_STR].asInt();
        Logs::info( "Queue length: {}", queue );
        return queue;
    }
    else
    {
        Logs::error( "Error: {}", mayBePayload.error() );
        return MR::unexpected( mayBePayload.error() );
    }
}

Json::Value metadataToJson( const MetadataParams& /* params */ )
{
    // v2 accepts only these flags; thresholds and the rest are derived by the service from order_type.
    // At  the moment just fill with defaults
    Json::Value metadataRoot;
    metadataRoot["no_airway"] = false;
    metadataRoot["no_combined_teeth"] = false;
    metadataRoot["no_mandible_nerve"] = false;
    return metadataRoot;
}

MR::Expected<std::string> submitCBCTTask(
    const std::string& cbctDataUrl, const std::string& cbctDataHash, const Json::Value& metadataJson )
{
    auto req = sDentalMeshRequest( "/v2/task", WebServices::Request::Method::Post, "Dev: post CBCT task" );
    if ( !req )
        return MR::unexpected( req.error() );

    Json::Value root;
    const char GUID_FIELD[] = "guid";
    const char METADATA_FIELD[] = "metadata";
    const char ORDER_TYPE_FIELD[] = "order_type";
    const char URL_FIELD[] = "url";

    root[URL_FIELD] = cbctDataUrl;
    // the default stl_ref_combo also orders the reformats, and only the STL models are used
    root[ORDER_TYPE_FIELD] = "stl_access";
    Json::Value& metadataRoot = root[METADATA_FIELD];
    metadataRoot = metadataJson;
    const std::string metadataHash = makeSHA256FromJson( metadataRoot );
    const std::string taskUID = makeTaskUid( cbctDataHash, metadataHash );
    root[GUID_FIELD] = taskUID;

    req->setBody( root.toStyledString() );

    const WebServices::Response resp =
        WebServices::sendRequestAndWait( std::move( *req ), { .timeoutMs = gRequestTimeoutMs } );

    auto mayBePayload = WebServices::parseResponsePayloadWithRequiredCode( resp, 201 /* 201 here! */ );
    if ( mayBePayload.has_value() )
    {
        const Json::Value& payload = mayBePayload.value();
        Logs::Sensitive::info( "Received: {}", payload.toStyledString() );
        const char RESPONSE_GUID_FIELD[] = "guid";

        std::string receivedUID = payload[RESPONSE_GUID_FIELD].asString();
        Logs::info( "Task UID: {}", receivedUID );

        if ( receivedUID != taskUID )
        {
            Logs::error( "UID sent {} is not equal to received one {}", taskUID, receivedUID );
        }

        return receivedUID;
    }
    else
    {
        Logs::error( "Error: {}", mayBePayload.error() );
        return MR::unexpected( mayBePayload.error() );
    }
}

MR::Expected<bool> taskExists( const std::string& taskGUID )
{
    auto req = sDentalMeshRequest( "/v2/task/" + taskGUID, WebServices::Request::Method::Get, "checkTaskExists" );
    if ( !req )
        return MR::unexpected( req.error() );

    const WebServices::Response resp =
        WebServices::sendRequestAndWait( std::move( *req ), { .timeoutMs = gRequestTimeoutMs } );

    // Only a definitive 404 means "no such task"; propagate every other failure.
    if ( resp.code == 404 )
        return false;
    if ( auto mayBePayload = WebServices::parseResponsePayloadWithRequiredCode( resp ); !mayBePayload )
        return MR::unexpected( mayBePayload.error() );
    return true;
}

MR::Expected<TaskStatusFull> checkTaskStatus( const std::string& taskGUID )
{
    auto req = sDentalMeshRequest( "/v2/task/" + taskGUID, WebServices::Request::Method::Get, "Dev: checkTaskStatus" );
    if ( !req )
        return MR::unexpected( req.error() );

    const WebServices::Response resp =
        WebServices::sendRequestAndWait( std::move( *req ), { .timeoutMs = gStatusRequestTimeoutMs } );

    auto mayBePayload = WebServices::parseResponsePayloadWithRequiredCode( resp );
    if ( mayBePayload.has_value() )
    {
        const Json::Value& payload = mayBePayload.value();
        Logs::Sensitive::info( "Received: {}", payload.toStyledString() );
        return sParseProgressData( payload );
    }
    else
    {
        Logs::error( "Error: {}", mayBePayload.error() );
        return MR::unexpected( mayBePayload.error() );
    }
}

MR::Expected<TaskStatusFull> abortTask( const std::string& taskGUID )
{
    auto req =
        sDentalMeshRequest( "/v2/task/" + taskGUID, WebServices::Request::Method::Delete, "Dev: Abort CBCT task" );
    if ( !req )
        return MR::unexpected( req.error() );

    const WebServices::Response resp =
        WebServices::sendRequestAndWait( std::move( *req ), { .timeoutMs = gRequestTimeoutMs } );

    auto mayBePayload = WebServices::parseResponsePayloadWithRequiredCode( resp );
    if ( mayBePayload.has_value() )
    {
        const Json::Value& payload = mayBePayload.value();
        Logs::Sensitive::info( "Received: {}", payload.toStyledString() );

        return sParseProgressData( payload );
    }
    else
    {
        Logs::error( "Error: {}", mayBePayload.error() );
        return MR::unexpected( mayBePayload.error() );
    }
}

} // namespace DMAPI
