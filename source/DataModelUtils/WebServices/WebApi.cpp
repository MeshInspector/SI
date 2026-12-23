#include "WebApi.h"

#include "CMSCommunication.h"
#include "WebAuthorization.h"
#include "WebRequestFuture.h"
#include "WebSettings.h"

#include "DataModel/Case.h"

#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRSystem.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

namespace
{

MR::Expected<WebServices::CloudSegmentationApi::SegmentationTaskInfo> parseSegmentationStatus(
    const Json::Value& respText )
{
    Logs::Sensitive::info( "Segmentation task status: {}", respText.toStyledString() );

    WebServices::CloudSegmentationApi::SegmentationTaskInfo info;
    info.id = respText["id"].asString();

    const std::string statusStr = respText["status"].asString();
    const auto status = magic_enum::enum_cast<WebServices::CloudSegmentationApi::TaskStatus>( statusStr );
    if ( !status )
        return MR::unexpected( "unknown status" );
    info.status = *status;

    if ( respText["meta"].isObject() )
        MLHelpers::JsonReflection::deserializeObject( info.meta, respText["meta"] );

    if ( respText["input"].isObject() )
    {
        for ( const auto& inInfo : respText["input"]["files"] )
        {
            info.input.push_back( { inInfo["id"].asString(), inInfo["name"].asString(), inInfo["path"].asString() } );
        }
    }

    if ( info.status == WebServices::CloudSegmentationApi::TaskStatus::Completed )
    {
        auto& output = respText["output"];
        if ( !output.isArray() )
            return MR::unexpected( "unexpected result output" );

        MLHelpers::JsonReflection::deserializeObject( info.output, respText["output"] );
    }

    info.created = std::chrono::system_clock::now();

    info.updated = std::chrono::system_clock::now();

    info.priority = WebServices::CloudSegmentationApi::TaskPriority::normal;

    return info;
}

MR::Expected<WebServices::CloudSegmentationApi::ArticulationTaskInfo> parseArticulationStatus(
    const Json::Value& respText )
{
    Logs::Sensitive::info( "Articulation task status: {}", respText.toStyledString() );

    WebServices::CloudSegmentationApi::ArticulationTaskInfo info;
    info.id = respText["id"].asString();

    const auto status =
        magic_enum::enum_cast<WebServices::CloudSegmentationApi::TaskStatus>( respText["status"].asString() );
    if ( !status )
        return MR::unexpected( "unknown status" );
    info.status = *status;

    if ( respText["meta"].isObject() )
        MLHelpers::JsonReflection::deserializeObject( info.meta, respText["meta"] );

    if ( info.status == WebServices::CloudSegmentationApi::TaskStatus::Completed )
    {
        auto& output = respText["output"];
        if ( !output.isArray() )
            return MR::unexpected( "unexpected result output" );

        MLHelpers::JsonReflection::deserializeObject( info.output, respText["output"] );
    }

    info.created = respText["created"].asString();
    info.updated = respText["updated"].asString();

    return info;
}

} // namespace

namespace WebServices
{

RequestSync::RequestSync( std::string url, int timeoutMs ) : request( std::move( url ) ), timeoutMs_( timeoutMs )
{
    request.setTimeout( timeoutMs_ );
}

Json::Value RequestSync::post()
{
    request.setMethod( MR::WebRequest::Method::Post );
    return sendRequestAndWait( request, { .timeoutMs = timeoutMs_ } );
}

Json::Value RequestSync::get()
{
    request.setMethod( MR::WebRequest::Method::Get );
    return sendRequestAndWait( request, { .timeoutMs = timeoutMs_ } );
}

MR::Expected<RequestSync> makeAuthorizedRequest(
    const std::string& url, const int timeoutMs, const std::unordered_map<std::string, std::string>& extraHeaders )
{
    if ( !WebServices::isWebAuthorizationEnabled() )
        return MR::unexpected( std::string( "No access token: web authorization is off" ) );
    const auto token = WebServices::WebAuthorization::instance().getAccessTokenRefreshIfNeeded();
    if ( !token || token->empty() )
    {
        Logs::Sensitive::warn( "No access token: {} is not sent", url );
        return MR::unexpected( token ? std::string( "No access token" ) : token.error() );
    }

    RequestSync req( url, timeoutMs );
    std::unordered_map<std::string, std::string> headers{
        { "Content-Type", "application/json" }, { "Authorization", "Bearer " + *token } };
    for ( const auto& [name, value] : extraHeaders )
        headers[name] = value;
    req.request.setHeaders( std::move( headers ) );
    return req;
}

MR::Expected<std::string> caseCodeForAiJob()
{
    const auto& theCase = DataModel::Case::instance();
    if ( !theCase.isFromCMS() )
        return MR::unexpected( std::string( "AI runs on a case stored in the cloud only, save the case there first" ) );
    return theCase.getCloudCMSId();
}

CloudSegmentationApi::CloudSegmentationApi( const std::string& apiUrl, const int requestTimeout )
  : apiEndpoint_( apiUrl ), timeout_( requestTimeout )
{}

MR::Expected<std::vector<CloudSegmentationApi::FileUploadInfo>> CloudSegmentationApi::initiateSession(
    const std::string& jobType, const std::vector<std::filesystem::path>& files )
{
    auto req = prepareRequest_( "", false );
    if ( !req )
        return MR::unexpected( req.error() );

    Json::Value reqBody;
    reqBody["jobType"] = jobType;
    reqBody["files"] = Json::Value( Json::arrayValue );
    for ( const auto& path : files )
    {
        Json::Value file;
        file["name"] = PathUtils::pathToString( path.filename() );
        reqBody["files"].append( file );
    }
    req->request.setBody( serializeJson( reqBody ) );
    Logs::Sensitive::info( "Request: {}", reqBody.toStyledString() );

    Json::Value resp = req->post();

    Logs::Sensitive::info( "Response: initiateSession(): {}", resp.toStyledString() );

    const auto respRes = WebServices::parseResponse( resp );
    if ( !respRes )
    {
        const std::string error = fmt::format( "Can't initiate segmentation session: {}", respRes.error() );
        return MR::unexpected( error );
    }
    const auto& respText = respRes.value();
    Logs::Sensitive::info( "{}", respText.toStyledString() );

    if ( !respText["jobId"] || !respText["jobId"].isString() )
    {
        const std::string error = "Can't initiate segmentation session because 'jobId' field does not exist";
        return MR::unexpected( error );
    }

    jobId_ = respText["jobId"].asString();

    std::vector<CloudSegmentationApi::FileUploadInfo> out;

    if ( respText.isMember( "files" ) && respText["files"].isArray() )
    {
        for ( const auto& file : respText["files"] )
        {
            CloudSegmentationApi::FileUploadInfo info;
            if ( file.isMember( "id" ) && file["id"].isString() )
            {
                info.id = file["id"].asString();
            }
            if ( file.isMember( "name" ) && file["name"].isString() )
            {
                info.filename = file["name"].asString();
            }
            if ( file.isMember( "uploadUrl" ) && file["uploadUrl"].isString() )
            {
                info.url = file["uploadUrl"].asString();
            }
            out.push_back( info );
        }
    }

    Logs::info( "Segmentation session inintiated; job id: {}, filesCount: {}", jobId_, out.size() );
    return out;
}

MR::Expected<void> CloudSegmentationApi::executeFileUpload(
    const CloudSegmentationApi::FileUploadInfo& info, std::istream& f )
{
    // [todo] - do not use intermediate files at future when WebRequest will be ready
    const auto tmpFolder = MR::UniqueTemporaryFolder();
    const std::filesystem::path tempFile = tmpFolder / u8"temp_forupload.tmp";

    std::ofstream tf( tempFile, std::ios::binary );
    tf << f.rdbuf();
    tf.flush();
    tf.close();

    const auto resUpload = WebServices::uploadFile( tempFile, info.url );
    if ( !resUpload )
        return MR::unexpected( resUpload.error() );

    return {};
}

MR::Expected<void> CloudSegmentationApi::executeFileUpload(
    const CloudSegmentationApi::FileUploadInfo& info, std::filesystem::path filename )
{
    std::ifstream f( filename, std::ifstream::ate | std::ifstream::binary );
    return executeFileUpload( info, f );
}

MR::Expected<CloudSegmentationApi::Id> CloudSegmentationApi::initiateSegmentationTask(
    const SegmentationTaskStartInfo& info )
{
    auto req = prepareRequest_( "/segmentation" );
    if ( !req )
        return MR::unexpected( req.error() );
    Json::Value reqBody;
    if ( info.occlusionDir )
    {
        reqBody["input"]["occlusionDirection"] = serializeVector3f( *info.occlusionDir );
    }
    for ( const auto& id : info.fileIds )
    {
        Json::Value node;
        node["fileId"] = id;
        reqBody["input"]["files"].append( node );
    }
    reqBody["referenceId"] = info.referenceId;
    switch ( info.priority )
    {
    case CloudSegmentationApi::TaskPriority::normal:
        reqBody["priority"] = "normal";
        break;
    case CloudSegmentationApi::TaskPriority::high:
        reqBody["priority"] = "high";
        break;
    case CloudSegmentationApi::TaskPriority::urgent:
        reqBody["priority"] = "urgent";
        break;
    default:
        break;
    }
    req->request.setBody( serializeJson( reqBody ) );
    Logs::Sensitive::info( "Response: initiateSegmentationTask(): {}", reqBody.toStyledString() );

    auto resp = req->post();

    Logs::Sensitive::info( "Response: initiateSegmentationTask(): {}", resp.toStyledString() );

    const auto respRes = WebServices::parseResponse( resp );
    if ( !respRes )
        return MR::unexpected( fmt::format( "Can't initiate segmentation task: {}", respRes.error() ) );

    const auto& respText = respRes.value();
    if ( !respText["id"].isString() )
        return MR::unexpected( "Can't initiate segmentation task because 'id' field does not exist" );

    auto id = respText["id"].asString();
    return id;
}

MR::Expected<CloudSegmentationApi::SegmentationTaskInfo> CloudSegmentationApi::fetchSegmentationStatus()
{
    std::string respText;
    auto req = prepareRequest_( "/status" );
    if ( !req )
        return MR::unexpected( req.error() );

    auto resp = req->get();

    Logs::Sensitive::info( "Response: fetchSegmentationStatus(): {}", resp.toStyledString() );

    const auto respRes = WebServices::parseResponse( resp );
    if ( !respRes )
        return MR::unexpected( fmt::format( "Segmentation task check status error: {}", respRes.error() ) );

    return parseSegmentationStatus( respRes.value() );
}

MR::Expected<CloudSegmentationApi::TaskId> CloudSegmentationApi::initiateArticulationTask(
    const ArticulationTaskStartInfo& info )
{
    auto req = prepareRequest_( "/articulation" );
    if ( !req )
        return MR::unexpected( req.error() );

    auto jsonBody = MLHelpers::JsonReflection::serializeObject( info );
    if ( !info.lower.occlusalDirection )
    {
        jsonBody["lower"].removeMember( "occlusalDirection" );
    }
    if ( !info.upper.occlusalDirection )
    {
        jsonBody["upper"].removeMember( "occlusalDirection" );
    }
    req->request.setBody( serializeJson( jsonBody ) );
    auto resp = req->post();

    Logs::Sensitive::info( "Response: initiateArticulationTask(): {}", resp.toStyledString() );

    const auto respRes = WebServices::parseResponse( resp );
    if ( !respRes )
        return MR::unexpected( fmt::format( "Can't initiate articulation task: {}", respRes.error() ) );

    const auto& respText = respRes.value();

    Logs::Sensitive::info( "Response: text initiateArticulationTask(): {}", respText.toStyledString() );

    TaskId result;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        result, respText );
    return result;
}

MR::Expected<CloudSegmentationApi::ArticulationTaskInfo> CloudSegmentationApi::fetchArticulationStatus()
{
    std::string respText;

    auto req = prepareRequest_( "/status" );
    if ( !req )
        return MR::unexpected( req.error() );

    auto resp = req->get();

    Logs::Sensitive::info( "Response: fetchArticulationStatus(): {}", resp.toStyledString() );

    const auto respRes = WebServices::parseResponse( resp );
    if ( !respRes )
        return MR::unexpected( fmt::format( "Articulation task check status error: {}", respRes.error() ) );

    return parseArticulationStatus( respRes.value() );
}

MR::Expected<void> CloudSegmentationApi::retrieveFile( const std::string& downloadUrl, std::ostream& f )
{
    // [todo] remove intermediate file save ahen WebRequest will be able to expose direct STD streams support
    const auto tmpFolder = MR::UniqueTemporaryFolder();
    const std::filesystem::path savePath = tmpFolder / u8"download.tmp";

    Logs::info( "retrieveFile attempt to save file by {}", PathUtils::pathToString( savePath ) );

    const auto resDownload = WebServices::downloadFile( downloadUrl, savePath, {}, {}, timeout_ );
    if ( !resDownload )
        return MR::unexpected( resDownload.error() );

    std::ifstream tempFile( savePath, std::ios_base::binary | std::ios_base::in );
    if ( !tempFile.good() )
        return MR::unexpected( "retrieveFile is not good" );

    f << tempFile.rdbuf();
    f.flush();
    tempFile.close();
    return {};
}

MR::Expected<void> CloudSegmentationApi::retrieveFile( const std::string& url, std::filesystem::path filename )
{
    std::ofstream f( filename, std::ios_base::trunc | std::ios_base::binary | std::ios_base::out );
    return retrieveFile( url, f );
}

MR::Expected<RequestSync> CloudSegmentationApi::prepareRequest_( const std::string& urlPath, const bool useJobId )
{
    std::string url = useJobId ? ( apiEndpoint_ + "/" + jobId_ + urlPath ) : ( apiEndpoint_ + urlPath );
    return makeAuthorizedRequest( url, timeout_ );
}
} // namespace WebServices
