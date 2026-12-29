#include "CMSCommunication.h"

#include "../i18n.h"
#include "../MainThread.h"
#include "Request.h"
#include "RequestedFilesOrder.h"
#include "RequestSending.h"
#include "WebAuthorization.h"
#include "WebSettings.h"
#include "WindowsRootCertificates.h"

#include "Settings/global_config.h"
#include "Utils/FatalErrors.h"
#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

namespace
{

// The urls take the first 5% of the progress of an upload, the files the rest
constexpr float cUploadUrlsProgress = 0.05f;

MR::Expected<std::string> getAccessToken()
{
    std::string accessToken;
    const auto res = WebServices::WebAuthorization::instance().getAccessTokenRefreshIfNeeded();
    if ( res.has_value() )
        accessToken = res.value();
    else
    {
        Logs::error( "{}", res.error() );
        return MR::unexpected( res.error() );
    }
    return accessToken;
}

// Token for request to @p service; empty where service takes requests without one and none could be had
MR::Expected<std::string> sFilesAccessToken( const WebServices::CaseFilesService& service )
{
    auto accessToken = WebServices::WebAuthorization::instance().getAccessTokenRefreshIfNeeded();
    if ( accessToken || service.tokenRequired )
    {
        if ( !accessToken )
            Logs::error( "{}", accessToken.error() );
        return accessToken;
    }
    Logs::warn( "Request to {} goes without Authorization: {}", service.casesUrl, accessToken.error() );
    return std::string{};
}

// Headers of json request; no Authorization for empty token
std::unordered_map<std::string, std::string> sFilesJsonHeaders( const std::string& accessToken )
{
    std::unordered_map<std::string, std::string> headers{ { "Content-Type", "application/json" } };
    if ( !accessToken.empty() )
        headers["Authorization"] = "Bearer " + accessToken;
    return headers;
}

// CMS as service of case files
WebServices::CaseFilesService sCmsFilesService( const bool ignoreLock )
{
    return { .casesUrl = WebServices::getEnvironment().webCaseManagementServiceUrl, .ignoreLock = ignoreLock };
}

// The request for the presigned urls of files of the case: to upload them to, or to download them from
WebServices::Request sS3FileDataRequest(
    const WebServices::CaseFilesService& service, const std::string& accessToken, const std::string& codeCMSId,
    const std::vector<std::string>& filePathsOnServer, const bool upload )
{
    const auto countFiles = filePathsOnServer.size();
    Json::Value body;
    for ( auto index = 0; index < countFiles; ++index )
        body["filePaths"][index] = filePathsOnServer[index];

    auto url = service.casesUrl + "/" + codeCMSId;
    if ( upload )
        url += "/uploads/presigned-urls";
    else
        url += "/files/download-url";

    WebServices::Request req( std::move( url ) );
    req.setMethod( WebServices::Request::Method::Post );
    req.setHeaders( sFilesJsonHeaders( accessToken ) );
    if ( service.ignoreLock )
        req.setParameters( { { "ignoreLock", *service.ignoreLock ? "true" : "false" } } );

    req.setBody( body.toStyledString() );
    Logs::Sensitive::info( "Request: {}", body.toStyledString() );
    return req;
}

// The urls of the answer, in the order the files were asked for
MR::Expected<std::vector<WebServices::S3FileDataResult>> sParseS3FileData(
    const WebServices::Response& resp, const std::vector<std::string>& filePathsOnServer )
{
    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    std::vector<WebServices::S3FileDataResult> res;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        res, parseRes.value() );

    return WebServices::orderByRequestedFilePaths( res, filePathsOnServer );
}

MR::Expected<void> getS3FileData(
    const WebServices::CaseFilesService& service, const std::string& codeCMSId,
    const std::vector<std::string>& filePathsOnServer, std::vector<WebServices::S3FileDataResult>& s3FileDataResults,
    const bool upload )
{
    s3FileDataResults.clear();

    const auto accessToken = sFilesAccessToken( service );
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    const auto resp = WebServices::sendRequestAndWait(
        sS3FileDataRequest( service, *accessToken, codeCMSId, filePathsOnServer, upload ),
        { .timeoutMs = upload ? std::optional<int>{} : service.downloadUrlsTimeoutMs } );
    auto orderedFileData = sParseS3FileData( resp, filePathsOnServer );
    if ( !orderedFileData )
        return MR::unexpected( orderedFileData.error() );

    s3FileDataResults = std::move( *orderedFileData );
    return {};
}

// The same without waiting: @p onDone gets the urls on the main thread
void sGetS3FileDataAsync(
    const std::string& codeCMSId, const std::vector<std::string>& filePathsOnServer, const bool ignoreLock,
    const bool upload,
    std::function<void( const MR::Expected<std::vector<WebServices::S3FileDataResult>>& urls )> onDone )
{
    WebServices::sendRequestWithoutWaiting(
        [codeCMSId, filePathsOnServer, ignoreLock,
         upload]( const std::string& accessToken ) -> MR::Expected<WebServices::Request>
        {
            return sS3FileDataRequest(
                sCmsFilesService( ignoreLock ), accessToken, codeCMSId, filePathsOnServer, upload );
        },
        {}, [filePathsOnServer, onDone = std::move( onDone )]( const WebServices::Response& resp )
        { onDone( sParseS3FileData( resp, filePathsOnServer ) ); } );
}

// The request telling the server the files are in place
WebServices::Request sUploadCompleteRequest(
    const WebServices::CaseFilesService& service, const std::string& accessToken, const std::string& codeCMSId,
    const std::vector<WebServices::S3FileDataResult>& uploadData )
{
    Json::Value body;
    for ( size_t index = 0; index < uploadData.size(); ++index )
        body["uids"][Json::ArrayIndex( index )] = uploadData[index].uid;

    WebServices::Request req( service.casesUrl + "/" + codeCMSId + "/uploads/complete" );
    req.setMethod( WebServices::Request::Method::Post );
    req.setHeaders( sFilesJsonHeaders( accessToken ) );
    if ( service.ignoreLock )
        req.setParameters( { { "ignoreLock", *service.ignoreLock ? "true" : "false" } } );
    req.setBody( body.toStyledString() );
    return req;
}

MR::Expected<void> sParseUploadComplete( const WebServices::Response& resp )
{
    Logs::Sensitive::debug( "{}", resp.toString() );
    const auto parseRes = WebServices::parseResponseWithRequiredCode( resp, 204 );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );
    return {};
}

MR::Expected<void> uploadComplete(
    const WebServices::CaseFilesService& service, const std::string& codeCMSId,
    const std::vector<WebServices::S3FileDataResult>& uploadData )
{
    const auto accessToken = sFilesAccessToken( service );
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );
    return sParseUploadComplete(
        WebServices::sendRequestAndWait( sUploadCompleteRequest( service, *accessToken, codeCMSId, uploadData ), {} ) );
}

// The same without waiting: @p onDone gets the answer on the main thread
void sUploadCompleteAsync(
    const std::string& codeCMSId, const std::vector<WebServices::S3FileDataResult>& uploadData, const bool ignoreLock,
    std::function<void( const MR::Expected<void>& completed )> onDone )
{
    WebServices::sendRequestWithoutWaiting(
        [codeCMSId, uploadData, ignoreLock]( const std::string& accessToken ) -> MR::Expected<WebServices::Request>
        { return sUploadCompleteRequest( sCmsFilesService( ignoreLock ), accessToken, codeCMSId, uploadData ); }, {},
        [onDone = std::move( onDone )]( const WebServices::Response& resp )
        { onDone( sParseUploadComplete( resp ) ); } );
}

MR::Expected<void> deleteFile( const std::string& codeCMSId, const std::string& fileUid )
{
    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/files/" + fileUid );
    req.setMethod( WebServices::Request::Method::Delete );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken.value() } } );

    const auto resp = WebServices::sendRequestAndWait( std::move( req ), {} );

    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = WebServices::parseResponseWithRequiredCode( resp, 204 );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    return {};
}

// What is wrong with the arguments of an export charge, checked before the token is asked for: an expired one would
// be renewed for a request that cannot be made. Empty when nothing is
std::string sCaseExportArgumentsError( const std::string& codeCMSId, const std::vector<std::string>& caseTypes )
{
    if ( codeCMSId.empty() )
        return CASE_CMS_CODE_NOT_SET;
    if ( caseTypes.empty() )
        return "caseTypes is required";
    return {};
}

// POST /v1/cases/export, without the way it is sent; its arguments are checked by sCaseExportArgumentsError
WebServices::Request sCaseExportRequest(
    const std::string& accessToken, const std::string& codeCMSId, const std::vector<std::string>& caseTypes )
{
    Json::Value body;
    body["caseCode"] = codeCMSId;
    for ( size_t i = 0; i < caseTypes.size(); ++i )
        body["caseTypes"][Json::ArrayIndex( i )] = caseTypes[i];

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/export" );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
    req.setMethod( WebServices::Request::Method::Post );
    req.setBody( body.toStyledString() );
    req.setLogName( "CMS Case Export Billing" );
    return req;
}

// The charges of an export from the answer of the CMS, logged
MR::Expected<WebServices::CaseExportResult> sParseCaseExportResponse( const WebServices::Response& resp )
{
    Logs::Sensitive::debug( "{}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    // Response wraps the billing details in a "billing" object; charges live there.
    WebServices::CaseExportResult result;
    const auto& billing = parseRes.value().isMember( "billing" ) ? parseRes.value()["billing"] : parseRes.value();
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>( result, billing );

    for ( const auto& charge : result.charges )
    {
        Logs::info(
            "CMS export charge: caseType={}, charged={}, balanceAfter={}", charge.caseType, charge.chargedCredits,
            charge.balanceAfter );
    }
    return result;
}

// POST /v1/cases/{code}/exports/reset, without the way it is sent; the code is checked by who asks
WebServices::Request sResetCaseExportCounterRequest( const std::string& accessToken, const std::string& codeCMSId )
{
    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/exports/reset" );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
    req.setMethod( WebServices::Request::Method::Post );
    req.setLogName( "CMS Reset Case Export Counter" );
    return req;
}

// The counter reset from the answer of the CMS; an error is logged
MR::Expected<WebServices::CaseExportResetResult> sParseResetCaseExportCounterResponse(
    const WebServices::Response& resp )
{
    Logs::Sensitive::debug( "{}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
    {
        Logs::error( "{}", parseRes.error() );
        return MR::unexpected( parseRes.error() );
    }

    WebServices::CaseExportResetResult result;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        result, parseRes.value() );
    return result;
}

// What the user is told when the urls of the files did not come
std::string sFailedToGetUrls( const std::vector<std::string>& filePathsOnServer, const std::string& error )
{
    Logs::error( "{}", error );
    return filePathsOnServer.size() == 1
        ? fmt::format( f_tr( "Failed to download file {} from server, error: {}" ), filePathsOnServer.front(), error )
        : fmt::format( f_tr( "Failed to download files from server, error: {}" ), error );
}

// Where each file goes and what the server says of it, in the order they were asked for (downloadResultOf)
std::vector<WebServices::CMSFileDownloadResult> sDownloadResults(
    const std::filesystem::path& folder, const std::vector<std::string>& filePathsOnServer,
    const std::vector<WebServices::S3FileDataResult>& urls )
{
    std::vector<WebServices::CMSFileDownloadResult> results( filePathsOnServer.size() );
    for ( size_t index = 0; index < results.size(); ++index )
        results[index] = WebServices::downloadResultOf( folder, urls[index] );
    return results;
}

struct DownloadFilesAsyncState
{
    std::vector<WebServices::S3FileDataResult> urls;
    std::vector<WebServices::CMSFileDownloadResult> results;
    WebServices::PostCMSDownloadFilesCallback onDone;
    MR::ProgressCallback progressCb;
};

// One file after another, as the synchronous download goes: the callback of each starts the next
void sDownloadNextFileAsync( const std::shared_ptr<DownloadFilesAsyncState>& state, const size_t index )
{
    if ( index == state->results.size() )
    {
        state->onDone( state->results );
        return;
    }

    const float step = 1.f / float( state->results.size() );
    const float progressEnd = float( index + 1 ) * step;
    WebServices::DownloadParams params;
    params.url = state->urls[index].url;
    params.filePath = state->results[index].path;
    params.async = true;
    params.progressCb = MR::subprogress( state->progressCb, float( index ) * step, progressEnd );
    params.postCollback = [state, index, progressEnd]( const std::filesystem::path&, const std::string& error )
    {
        if ( !error.empty() )
        {
            state->onDone( MR::unexpected( error ) );
            return;
        }
        if ( !MR::reportProgress( state->progressCb, progressEnd ) )
        {
            state->onDone( MR::unexpected( MR::stringOperationCanceled() ) );
            return;
        }
        sDownloadNextFileAsync( state, index + 1 );
    };
    WebServices::downloadFile( params );
}

// What the user is told when the urls to upload the files to did not come
std::string sFailedToGetUploadUrls( const std::vector<std::string>& filePathsOnServer, const std::string& error )
{
    Logs::error( "{}", error );
    return filePathsOnServer.size() == 1
        ? fmt::format( f_tr( "Failed to upload file {} to server, error: {}" ), filePathsOnServer.front(), error )
        : fmt::format( f_tr( "Failed to upload files to server, error: {}" ), error );
}

// What S3 answered a file was put to it with, the progress of the file finished first
MR::Expected<void> sParseUploadResponse( const WebServices::Response& resp, const MR::ProgressCallback& progressCb )
{
    Logs::Sensitive::debug( "{}", resp.toString() );
    if ( !MR::reportProgress( progressCb, 1.f ) )
        return MR::unexpected( MR::stringOperationCanceled() );
    const auto parseRes = WebServices::parseResponseWithRequiredCodes( resp, { 200, 201 } );
    if ( !parseRes )
        return MR::unexpected( parseRes.error() );
    return {};
}

struct UploadFilesAsyncState
{
    std::string codeCMSId;
    bool ignoreLock = false;
    std::vector<WebServices::UploadFileData> filesData;
    std::vector<WebServices::S3FileDataResult> urls;
    WebServices::PostCMSUploadFilesCallback onDone;
    MR::ProgressCallback progressCb;
};

// One file after another, as the synchronous upload goes: the callback of each starts the next, and the last one
// tells the server they are all in place
void sUploadNextFileAsync( const std::shared_ptr<UploadFilesAsyncState>& state, const size_t index )
{
    if ( index == state->filesData.size() )
    {
        sUploadCompleteAsync(
            state->codeCMSId, state->urls, state->ignoreLock,
            [state]( const MR::Expected<void>& completed )
            {
                if ( !completed )
                {
                    Logs::error( "{}", completed.error() );
                    state->onDone( MR::unexpected( completed.error() ) );
                    return;
                }
                std::vector<WebServices::CMSFile> results;
                for ( const auto& url : state->urls )
                    results.push_back( { url.filePath, url.uid } );
                state->onDone( results );
            } );
        return;
    }

    const float step = ( 1.f - cUploadUrlsProgress ) / float( state->filesData.size() );
    const float progressStart = cUploadUrlsProgress + float( index ) * step;
    const float progressEnd = progressStart + step;
    WebServices::uploadFileAsync(
        state->filesData[index].path, state->urls[index].url,
        [state, index, progressEnd]( const MR::Expected<void>& uploaded )
        {
            if ( !uploaded )
            {
                Logs::error( "{}", uploaded.error() );
                state->onDone( MR::unexpected( uploaded.error() ) );
                return;
            }
            if ( !MR::reportProgress( state->progressCb, progressEnd ) )
            {
                state->onDone( MR::unexpected( MR::stringOperationCanceled() ) );
                return;
            }
            sUploadNextFileAsync( state, index + 1 );
        },
        MR::subprogress( state->progressCb, progressStart, progressEnd ) );
}

WebServices::Request sSetCaseStatusRequest(
    const std::string& accessToken, const std::string& codeCMSId, const std::string& status )
{
    Json::Value body;
    body["status"] = status;

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/status" );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
    req.setMethod( WebServices::Request::Method::Put );
    req.setBody( body.toStyledString() );
    req.setLogName( "CMS Case Set Status" );
    return req;
}

// The case card the server answers a change of the case with
MR::Expected<WebServices::CaseDataResult> sParseCaseData( const WebServices::Response& resp )
{
    Logs::Sensitive::debug( "{}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
    {
        Logs::error( "{}", parseRes.error() );
        return MR::unexpected( parseRes.error() );
    }

    WebServices::CaseDataResult result;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        result, parseRes.value() );
    return result;
}

MR::Expected<void> sCheckCaseCode( const std::string& codeCMSId )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );
    if ( !WebServices::isWellFormedCaseCode( codeCMSId ) )
    {
        Logs::error( "Get case info: {} is not a case code", codeCMSId );
        return MR::unexpected( fmt::format( f_tr( "\"{}\" is not a case code" ), codeCMSId ) );
    }
    return {};
}

WebServices::Request sGetCaseInfoRequest( const std::string& accessToken, const std::string& codeCMSId )
{
    WebServices::Request req( WebServices::getEnvironment().webCaseManagementServiceUrl + "/" + codeCMSId );
    req.setHeaders( { { "Authorization", "Bearer " + accessToken } } );
    req.setMethod( WebServices::Request::Method::Get );
    req.setLogName( "CMS Get Case Info" );
    return req;
}

// The card of the case, its failure told the user with the code of the case
MR::Expected<WebServices::CaseDataResult> sParseCaseInfo(
    const WebServices::Response& resp, const std::string& codeCMSId )
{
    Logs::Sensitive::debug( "{}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
    {
        // Our wrapper text is translated; the server error (parseRes.error()) stays English.
        Logs::error( "Get case info: {} failed, error: {}", codeCMSId, parseRes.error() );
        return MR::unexpected(
            fmt::format(
                f_tr( "Failed to load information for case {} from server, error: {}" ), codeCMSId,
                parseRes.error() ) );
    }

    // the reflection throws on a missing member: an answer of another endpoint ends here instead
    constexpr auto caseCardFlags = MLHelpers::JsonReflection::Flags::allowUnusedItems;
    const Json::Value& caseCard = parseRes.value();
    std::optional<std::string> notCaseCardReason;
    if ( !caseCard.isObject() )
        notCaseCardReason = "not an object";
    else if (
        const auto missingMember =
            MLHelpers::JsonReflection::findMissingRequiredMember<caseCardFlags, WebServices::CaseDataResult>(
                caseCard ) )
        notCaseCardReason = "no member " + *missingMember;
    if ( notCaseCardReason )
    {
        Logs::error( "Get case info: {} failed, the answer is not a case card: {}", codeCMSId, *notCaseCardReason );
        return MR::unexpected(
            fmt::format(
                f_tr( "Failed to load information for case {} from server, error: {}" ), codeCMSId,
                s_tr( "the answer is not a case card" ) ) );
    }

    WebServices::CaseDataResult result;
    MLHelpers::JsonReflection::deserializeObject<caseCardFlags>( result, caseCard );
    return result;
}

WebServices::Request sGetApplicationLinksRequest( const std::string& accessToken, const std::string& codeCMSId )
{
    WebServices::Request req(
        WebServices::getEnvironment().webCaseManagementServiceUrl + "/" + codeCMSId + "/application-links" );
    req.setHeaders( { { "Authorization", "Bearer " + accessToken } } );
    req.setMethod( WebServices::Request::Method::Get );
    req.setLogName( "CMS Get Application Links" );
    return req;
}

// Read by hand: answer carries links of patient viewer too, which are not taken yet
MR::Expected<WebServices::ApplicationLinks> sParseApplicationLinks( const WebServices::Response& resp )
{
    const auto payload = WebServices::parseResponsePayloadWithRequiredCode( resp, 200 );
    if ( !payload )
        return MR::unexpected( payload.error() );
    // operator[] of jsoncpp throws on anything but object
    if ( !payload->isObject() )
        return MR::unexpected( std::string( "Answer is not an object" ) );

    const auto link = [&payload]( const char* const key )
    {
        return ( *payload )[key].isString() ? ( *payload )[key].asString() : std::string();
    };
    return WebServices::ApplicationLinks{ .appLink = link( "appLink" ), .viewerLink = link( "viewerLink" ) };
}

WebServices::Request sSetCaseStatusApprovalRequest(
    const std::string& accessToken, const std::string& codeCMSId, const std::string& status )
{
    Json::Value body;
    body["approvalStatus"] = status;

    WebServices::Request req(
        WebServices::getEnvironment().webCaseManagementServiceUrl + "/" + codeCMSId + "/approval-status" );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
    req.setMethod( WebServices::Request::Method::Put );
    req.setBody( body.toStyledString() );
    req.setLogName( "CMS Case Set Approval Status" );
    return req;
}

// What happened to a setup, approve or reject, for the history the web panel writes from these events
WebServices::Request sRevisionEventRequest(
    const std::string& accessToken, const std::string& codeCMSId, const std::string& revisionName,
    const std::string& revisionUid, const std::string& event, const std::string& logName )
{
    Json::Value body;
    body["revisionUid"] = revisionUid;
    body["revisionName"] = revisionName;

    WebServices::Request req(
        WebServices::getEnvironment().webCaseManagementServiceUrl + "/" + codeCMSId + "/revisions/" + event );
    req.setMethod( WebServices::Request::Method::Post );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
    req.setBody( body.toStyledString() );
    req.setLogName( logName );
    return req;
}

MR::Expected<void> sParseRevisionEvent( const WebServices::Response& resp )
{
    Logs::Sensitive::debug( "{}", resp.toString() );
    const auto parseRes = WebServices::parseResponseWithRequiredCode( resp, 204 );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );
    return {};
}

// Both events of a revision are the same request but for the verb at the end of the url and the name
// it is logged under
MR::Expected<void> sRevisionEvent(
    const std::string& codeCMSId, const std::string& revisionName, const std::string& revisionUid,
    const std::string& event, const std::string& logName )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    return sParseRevisionEvent(
        WebServices::sendRequestAndWait(
            sRevisionEventRequest( *accessToken, codeCMSId, revisionName, revisionUid, event, logName ), {} ) );
}

// The same without waiting: @p onDone gets the answer on the main thread
void sRevisionEventAsync(
    const std::string& codeCMSId, const std::string& revisionName, const std::string& revisionUid,
    const std::string& event, const std::string& logName, std::function<void( const MR::Expected<void>& )> onDone )
{
    if ( codeCMSId.empty() )
    {
        onDone( MR::unexpected( CASE_CMS_CODE_NOT_SET ) );
        return;
    }

    WebServices::sendRequestWithoutWaiting(
        [codeCMSId, revisionName, revisionUid, event,
         logName]( const std::string& accessToken ) -> MR::Expected<WebServices::Request>
        { return sRevisionEventRequest( accessToken, codeCMSId, revisionName, revisionUid, event, logName ); },
        {}, [onDone = std::move( onDone )]( const WebServices::Response& resp )
        { onDone( sParseRevisionEvent( resp ) ); } );
}

// What the server takes as "sort" for @p order: field of file and direction
const char* sCaseFilesOrderParameter( const WebServices::CaseFilesOrder order )
{
    switch ( order )
    {
    case WebServices::CaseFilesOrder::KeyAsc:
        return "key,asc";
    case WebServices::CaseFilesOrder::KeyDesc:
        return "key,desc";
    case WebServices::CaseFilesOrder::UpdatedAsc:
        return "updatedAt,asc";
    case WebServices::CaseFilesOrder::UpdatedDesc:
        return "updatedAt,desc";
    case WebServices::CaseFilesOrder::CreatedAsc:
        return "createdAt,asc";
    case WebServices::CaseFilesOrder::CreatedDesc:
        return "createdAt,desc";
    }
    MLHelpers::fatalError( "Unknown order of the files of a case" );
}

// The request for one page of the files of the case
WebServices::Request sCaseFilesListRequest(
    const std::string& accessToken, const std::string& codeCMSId, const std::string& searchTerm,
    const WebServices::CaseFilesListParams& params )
{
    WebServices::Request req( WebServices::getEnvironment().webCaseManagementServiceUrl + "/" + codeCMSId + "/files" );
    req.setHeaders( { { "Authorization", "Bearer " + accessToken } } );
    req.setParameters(
        { { "searchTerm", searchTerm },
          { "page", params.page ? fmt::format( "{}", *params.page ) : std::string() },
          { "size", params.pageSize ? fmt::format( "{}", *params.pageSize ) : std::string() },
          { "sort", sCaseFilesOrderParameter( params.order ) } } );
    req.setMethod( WebServices::Request::Method::Get );
    req.setLogName( "CMS Case Files Info" );
    return req;
}

MR::Expected<WebServices::CMSFilesInfoResult> sParseCaseFilesList( const WebServices::Response& resp )
{
    Logs::Sensitive::debug( "{}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
    {
        Logs::error( "Files of the case were not listed: {}", parseRes.error() );
        return MR::unexpected( parseRes.error() );
    }

    WebServices::CMSFilesInfoResult result;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        result, parseRes.value() );
    return result;
}

} // namespace

namespace S3
{

const int cTimeout = 10 * 60 * 1000; // 10 min
const std::string cLogName = "S3";

WebServices::Request uploadWithPresignedUrl(
    const std::string& url, const std::filesystem::path& file, MR::ProgressCallback callback )
{
    WebServices::fetchMissingWindowsRootCertificate( url );
    WebServices::Request req( url );
    req.setMethod( WebServices::Request::Method::Put );
    req.setInputPath( file );
    if ( callback )
        req.setUploadProgressCallback( std::move( callback ) );
    req.setTimeout( cTimeout );
    req.setLogName( cLogName );
    return req;
}

WebServices::Request downloadWithPresignedUrl(
    const std::string& url, const std::filesystem::path& file, MR::ProgressCallback callback )
{
    WebServices::fetchMissingWindowsRootCertificate( url );
    WebServices::Request req( url );
    req.setMethod( WebServices::Request::Method::Get );
    req.setOutputPath( file );
    if ( callback )
        req.setDownloadProgressCallback( std::move( callback ) );
    req.setTimeout( cTimeout );
    req.setLogName( cLogName );
    return req;
}

} // namespace S3

namespace WebServices
{

MR::Expected<S3FileDataResult> getS3FileDataByUid(
    const std::string& codeCMSId, const std::string& fileUid, const bool ignoreLock )
{
    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    if ( codeCMSId.empty() )
        return MR::unexpected( "Empty codeCMSId" );

    if ( fileUid.empty() )
        return MR::unexpected( "Empty fileUid" );

    auto url = WebServices::getEnvironment().webCaseManagementServiceUrl + "/" + codeCMSId + "/files/" + fileUid +
        "/download-url";
    WebServices::Request req( std::move( url ) );
    req.setMethod( WebServices::Request::Method::Get );
    req.setHeaders( { { "Authorization", "Bearer " + accessToken.value() } } );
    req.setParameters( { { "ignoreLock", ignoreLock ? "true" : "false" } } );

    const auto resp = WebServices::sendRequestAndWait( std::move( req ), {} );

    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    S3FileDataResult res;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        res, parseRes.value() );

    return res;
}

MR::Expected<CaseDataResult> createCase( const DataModel::CaseMetadata& caseMetadata )
{
    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    static const auto setValue = []( Json::Value& body, const std::string& key, const std::string& value )
    {
        if ( value.empty() )
            body[key] = Json::ValueType::nullValue;
        else
            body[key] = value;
    };

    const auto& accountUid = WebServices::WebAuthorization::instance().getCredentials().permissions.accountUid;

    Json::Value body;
    setValue( body, "caseName", caseMetadata.caseName );
    body["caseType"] = Utils::getStringByCaseTypeUpper( caseMetadata.caseType );
    setValue( body, "doctorFirstName", caseMetadata.doctorFirstName );
    setValue( body, "doctorLastName", caseMetadata.doctorLastName );
    setValue( body, "patientFirstName", caseMetadata.patientFirstName );
    setValue( body, "patientLastName", caseMetadata.patientLastName );
    setValue( body, "externalId", caseMetadata.externalId );
    setValue( body, "description", caseMetadata.comment );
    setValue( body, "accountUid", accountUid );

    if ( !caseMetadata.parentCaseCMSId.empty() )
    {
        CaseLinkedCase link{
            std::string( magic_enum::enum_name( DataModel::CaseLinkType::REFINED_CASE ) ),
            caseMetadata.parentCaseCMSId };
        body["linkedCases"].append( MLHelpers::JsonReflection::serializeObject( link ) );
    }

    const auto& url = getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url );
    req.setMethod( WebServices::Request::Method::Post );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken.value() } } );
    req.setBody( body.toStyledString() );

    const auto resp = WebServices::sendRequestAndWait( std::move( req ), {} );
    Logs::Sensitive::debug( "{}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( parseRes.has_value() )
    {
        CaseDataResult res;
        MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
            res, parseRes.value() );
        return res;
    }
    Logs::error( "{}", parseRes.error() );
    return MR::unexpected( parseRes.error() );
}

bool isWellFormedCaseCode( const std::string_view code )
{
    const auto isCodeCharacter = []( const char character )
    {
        return std::isalnum( static_cast<unsigned char>( character ) ) || character == '-' || character == '_';
    };
    return !code.empty() && std::ranges::all_of( code, isCodeCharacter );
}

MR::Expected<CaseDataResult> getCaseInfo( const std::string& codeCMSId )
{
    if ( const auto codeChecked = sCheckCaseCode( codeCMSId ); !codeChecked )
        return MR::unexpected( codeChecked.error() );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    return sParseCaseInfo(
        WebServices::sendRequestAndWait( sGetCaseInfoRequest( *accessToken, codeCMSId ), {} ), codeCMSId );
}

void getCaseInfoAsync(
    const std::string& codeCMSId, std::function<void( const MR::Expected<CaseDataResult>& caseInfo )> onDone )
{
    if ( const auto codeChecked = sCheckCaseCode( codeCMSId ); !codeChecked )
    {
        onDone( MR::unexpected( codeChecked.error() ) );
        return;
    }

    // token of session comes as parameter: renewed without waiting in wasm, on worker of request on desktop
    sendRequestWithoutWaiting(
        [codeCMSId]( const std::string& accessToken ) -> MR::Expected<WebServices::Request>
        { return sGetCaseInfoRequest( accessToken, codeCMSId ); }, {},
        [onDone = std::move( onDone ), codeCMSId]( const WebServices::Response& resp )
        { onDone( sParseCaseInfo( resp, codeCMSId ) ); } );
}

MR::Expected<ApplicationLinks> getApplicationLinks( const std::string& codeCMSId )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    // opening and creating of case wait for it: short limit, link built from config serves without answer
    constexpr int cTimeoutMs = 10 * 1000;
    return sParseApplicationLinks(
        WebServices::sendRequestAndWait(
            sGetApplicationLinksRequest( *accessToken, codeCMSId ), { .timeoutMs = cTimeoutMs } ) );
}

MR::Expected<CaseDataResult> setCaseStatus( const std::string& codeCMSId, const std::string& status )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    return sParseCaseData(
        WebServices::sendRequestAndWait( sSetCaseStatusRequest( *accessToken, codeCMSId, status ), {} ) );
}

void setCaseStatusAsync(
    const std::string& codeCMSId, const std::string& status,
    std::function<void( const MR::Expected<CaseDataResult>& changed )> onDone )
{
    if ( codeCMSId.empty() )
    {
        onDone( MR::unexpected( CASE_CMS_CODE_NOT_SET ) );
        return;
    }

    sendRequestWithoutWaiting(
        [codeCMSId, status]( const std::string& accessToken ) -> MR::Expected<WebServices::Request>
        { return sSetCaseStatusRequest( accessToken, codeCMSId, status ); }, {},
        [onDone = std::move( onDone )]( const WebServices::Response& resp ) { onDone( sParseCaseData( resp ) ); } );
}

void chargeCaseExportAsync(
    const std::string& codeCMSId, const std::vector<std::string>& caseTypes, CaseExportCallback onDone )
{
    if ( const auto error = sCaseExportArgumentsError( codeCMSId, caseTypes ); !error.empty() )
    {
        Logs::error( "Failed to charge case export on CMS: {}", error );
        // with next command of main thread, as answer of request comes: never inside this call
        if ( onDone )
            Threading::MainThread::postOwn(
                [onDone, error]()
                {
                    // as every answer of a request: none once the application is ending
                    if ( !Threading::stopRequested() )
                        onDone( MR::unexpected( error ) );
                } );
        return;
    }
    sendRequestWithoutWaiting(
        [codeCMSId, caseTypes]( const std::string& accessToken ) -> MR::Expected<WebServices::Request>
        { return sCaseExportRequest( accessToken, codeCMSId, caseTypes ); }, {},
        [onDone = std::move( onDone )]( const WebServices::Response& resp )
        {
            const auto charged = sParseCaseExportResponse( resp );
            if ( !charged )
            {
                Logs::error( "Failed to charge case export on CMS: {}", charged.error() );
                if ( onDone )
                    onDone( MR::unexpected( charged.error() ) );
                return;
            }
            // the balance the UI shows comes with the permissions
            WebServices::WebAuthorization::instance().updatePermissionsAsync();
            if ( onDone )
                onDone( {} );
        } );
}

MR::Expected<CaseExportResult> chargeCaseExportSync(
    const std::string& codeCMSId, const std::vector<std::string>& caseTypes )
{
    if ( const auto error = sCaseExportArgumentsError( codeCMSId, caseTypes ); !error.empty() )
    {
        Logs::error( "Failed to charge case export on CMS: {}", error );
        return MR::unexpected( error );
    }
    // why there is none is logged by getAccessToken()
    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );
    const auto charged =
        sParseCaseExportResponse( sendRequestAndWait( sCaseExportRequest( *accessToken, codeCMSId, caseTypes ), {} ) );
    if ( !charged )
        Logs::error( "Failed to charge case export on CMS: {}", charged.error() );
    return charged;
}

void resetCaseExportCounterAsync( const std::string& codeCMSId, ResetCaseExportCounterCallback callback )
{
    // before the token is asked for, and answered with next command of main thread, as chargeCaseExportAsync
    if ( codeCMSId.empty() )
    {
        Logs::error( "Failed to reset case export counter on CMS: {}", CASE_CMS_CODE_NOT_SET );
        if ( callback )
            Threading::MainThread::postOwn(
                [callback]()
                {
                    if ( !Threading::stopRequested() )
                        callback( MR::unexpected( CASE_CMS_CODE_NOT_SET ) );
                } );
        return;
    }
    sendRequestWithoutWaiting(
        [codeCMSId]( const std::string& accessToken ) -> MR::Expected<WebServices::Request>
        { return sResetCaseExportCounterRequest( accessToken, codeCMSId ); }, {},
        [callback = std::move( callback )]( const WebServices::Response& resp )
        {
            auto reset = sParseResetCaseExportCounterResponse( resp );
            if ( callback )
                callback( std::move( reset ) );
        } );
}

MR::Expected<CaseDataResult> setCaseStatusApproval( const std::string& codeCMSId, const std::string& status )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    return sParseCaseData(
        WebServices::sendRequestAndWait( sSetCaseStatusApprovalRequest( *accessToken, codeCMSId, status ), {} ) );
}

void setCaseStatusApprovalAsync(
    const std::string& codeCMSId, const std::string& status,
    std::function<void( const MR::Expected<CaseDataResult>& changed )> onDone )
{
    if ( codeCMSId.empty() )
    {
        onDone( MR::unexpected( CASE_CMS_CODE_NOT_SET ) );
        return;
    }

    sendRequestWithoutWaiting(
        [codeCMSId, status]( const std::string& accessToken ) -> MR::Expected<WebServices::Request>
        { return sSetCaseStatusApprovalRequest( accessToken, codeCMSId, status ); }, {},
        [onDone = std::move( onDone )]( const WebServices::Response& resp ) { onDone( sParseCaseData( resp ) ); } );
}

MR::Expected<CMSFilesInfoResult> getCaseFilesList(
    const std::string& codeCMSId, const std::string& searchTerm, const CaseFilesListParams& params )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    return sParseCaseFilesList(
        WebServices::sendRequestAndWait( sCaseFilesListRequest( *accessToken, codeCMSId, searchTerm, params ), {} ) );
}

void getCaseFilesListAsync(
    const std::string& codeCMSId, const std::string& searchTerm, const CaseFilesListParams& params,
    std::function<void( const MR::Expected<CMSFilesInfoResult>& files )> onDone )
{
    if ( codeCMSId.empty() )
    {
        onDone( MR::unexpected( CASE_CMS_CODE_NOT_SET ) );
        return;
    }

    // token of session comes as parameter: renewed without waiting in wasm, on worker of request on desktop
    sendRequestWithoutWaiting(
        [codeCMSId, searchTerm, params]( const std::string& accessToken ) -> MR::Expected<WebServices::Request>
        { return sCaseFilesListRequest( accessToken, codeCMSId, searchTerm, params ); }, {},
        [onDone = std::move( onDone )]( const WebServices::Response& resp )
        { onDone( sParseCaseFilesList( resp ) ); } );
}

MR::Expected<void> uploadFile(
    const std::filesystem::path& filePath, const std::string& url, MR::ProgressCallback progressCb )
{
    Logs::info( "Uploading {}...", PathUtils::pathToString( filePath ) );

    WebServices::Request req = S3::uploadWithPresignedUrl( url, filePath, progressCb );

    // the timeout the request carries is repeated here, or the wait would give up on a long upload
    // minutes before the request itself does
    return sParseUploadResponse(
        WebServices::sendRequestAndWait( std::move( req ), { .timeoutMs = S3::cTimeout } ), progressCb );
}

void uploadFileAsync(
    const std::filesystem::path& filePath, const std::string& url,
    const std::function<void( const MR::Expected<void>& uploaded )>& onDone, const MR::ProgressCallback& progressCb )
{
    Logs::info( "Uploading {}...", PathUtils::pathToString( filePath ) );

    // progress, where there is one, cuts upload short once application is ending: its worker is waited for at exit
    const auto progress = progressCb ? Threading::stoppable( progressCb ) : progressCb;
    // made where it is sent from: in place in wasm, which holds no worker, on worker that waits for it on desktop,
    // where making it may fetch root certificate
    sendRequestWithoutWaiting(
        [url, filePath, progress]() -> MR::Expected<WebServices::Request>
        { return S3::uploadWithPresignedUrl( url, filePath, progress ); }, { .timeoutMs = S3::cTimeout },
        [onDone, progressCb]( const WebServices::Response& resp )
        { onDone( sParseUploadResponse( resp, progressCb ) ); } );
}

MR::Expected<CMSFile> uploadFileToServerSync(
    const std::string& codeCMSId, const UploadFileData& fileData, const bool ignoreLock,
    const MR::ProgressCallback& progressCb )
{
    const auto result = uploadFilesToServerSync( codeCMSId, { fileData }, ignoreLock, progressCb );
    if ( !result )
        return MR::unexpected( result.error() );

    return result.value()[0];
}

MR::Expected<std::vector<CMSFile>> uploadFilesToServerSync(
    const std::string& codeCMSId, const std::vector<UploadFileData>& filesData, const bool ignoreLock,
    const MR::ProgressCallback& progressCb )
{
    return uploadFilesToServiceSync( sCmsFilesService( ignoreLock ), codeCMSId, filesData, progressCb );
}

MR::Expected<std::vector<CMSFile>> uploadFilesToServiceSync(
    const CaseFilesService& service, const std::string& codeCMSId, const std::vector<UploadFileData>& filesData,
    const MR::ProgressCallback& progressCb )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    if ( filesData.size() < 1 )
        return MR::unexpected( "No files for uploading" );

    float progressEnd = 0.f;

    if ( !MR::reportProgress( progressCb, progressEnd ) )
        return MR::unexpected( MR::stringOperationCanceled() );

    float progressStart = progressEnd;
    progressEnd = cUploadUrlsProgress;

    const auto countFiles = filesData.size();

    std::vector<std::string> fileNames;
    for ( const auto& fileData : filesData )
        fileNames.push_back( fileData.pathOnServer );

    std::vector<S3FileDataResult> dataForUploading;
    const auto resGetDataForUploading = getS3FileData( service, codeCMSId, fileNames, dataForUploading, true );
    if ( !resGetDataForUploading )
    {
        return MR::unexpected(
            service.errorsForUser ? sFailedToGetUploadUrls( fileNames, resGetDataForUploading.error() )
                                  : resGetDataForUploading.error() );
    }

    if ( !MR::reportProgress( progressCb, progressEnd ) )
        return MR::unexpected( MR::stringOperationCanceled() );

    progressStart = progressEnd;
    float progressStep = ( 1.f - progressStart ) / countFiles;
    for ( auto index = 0; index < countFiles; ++index )
    {
        progressEnd = progressStart + progressStep;
        const auto resUpload = uploadFile(
            filesData[index].path, dataForUploading[index].url,
            MR::subprogress( progressCb, progressStart, progressEnd ) );
        if ( !resUpload )
        {
            if ( service.errorsForUser )
                Logs::error( "{}", resUpload.error() );
            return MR::unexpected( resUpload.error() );
        }
        if ( !MR::reportProgress( progressCb, progressEnd ) )
            return MR::unexpected( MR::stringOperationCanceled() );
        progressStart = progressEnd;
    }

    const auto resCompleted = uploadComplete( service, codeCMSId, dataForUploading );
    if ( !resCompleted )
    {
        if ( service.errorsForUser )
            Logs::error( "{}", resCompleted.error() );
        return MR::unexpected( resCompleted.error() );
    }

    std::vector<CMSFile> results;
    for ( const auto& res : dataForUploading )
        results.push_back( { res.filePath, res.uid } );

    return results;
}

void uploadFilesToServerAsync(
    const std::string& codeCMSId, const std::vector<UploadFileData>& filesData, const bool ignoreLock,
    PostCMSUploadFilesCallback onDone, const MR::ProgressCallback& progressCb )
{
    if ( codeCMSId.empty() )
    {
        onDone( MR::unexpected( CASE_CMS_CODE_NOT_SET ) );
        return;
    }
    if ( filesData.empty() )
    {
        onDone( MR::unexpected( "No files for uploading" ) );
        return;
    }
    if ( !MR::reportProgress( progressCb, 0.f ) )
    {
        onDone( MR::unexpected( MR::stringOperationCanceled() ) );
        return;
    }

    std::vector<std::string> fileNames;
    for ( const auto& fileData : filesData )
        fileNames.push_back( fileData.pathOnServer );

    // the urls, each file and the completion come back in callbacks: waited for, they would be synchronous requests
    // on the only thread of the single threaded build
    sGetS3FileDataAsync(
        codeCMSId, fileNames, ignoreLock, /*upload=*/true,
        [codeCMSId, ignoreLock, filesData, fileNames, onDone = std::move( onDone ),
         progressCb]( const MR::Expected<std::vector<S3FileDataResult>>& urls )
        {
            if ( !urls )
            {
                onDone( MR::unexpected( sFailedToGetUploadUrls( fileNames, urls.error() ) ) );
                return;
            }
            if ( !MR::reportProgress( progressCb, cUploadUrlsProgress ) )
            {
                onDone( MR::unexpected( MR::stringOperationCanceled() ) );
                return;
            }
            sUploadNextFileAsync(
                std::make_shared<UploadFilesAsyncState>( UploadFilesAsyncState{
                    .codeCMSId = codeCMSId,
                    .ignoreLock = ignoreLock,
                    .filesData = filesData,
                    .urls = *urls,
                    .onDone = onDone,
                    .progressCb = progressCb } ),
                0 );
        } );
}

MR::Expected<CMSFile> uploadFileToServerSync(
    const std::string& codeCMSId, const std::filesystem::path& filePath, const bool ignoreLock,
    const MR::ProgressCallback& progressCb )
{
    return uploadFileToServerSync(
        codeCMSId, { filePath, PathUtils::pathToString( filePath.filename() ) }, ignoreLock, progressCb );
}

MR::Expected<std::vector<CMSFile>> uploadFilesToServerSync(
    const std::string& codeCMSId, const std::vector<std::filesystem::path>& filePaths, const bool ignoreLock,
    const MR::ProgressCallback& progressCb )
{
    std::vector<UploadFileData> filesData;
    for ( const auto& filePath : filePaths )
        filesData.push_back( { filePath, PathUtils::pathToString( filePath.filename() ) } );
    return uploadFilesToServerSync( codeCMSId, filesData, ignoreLock, progressCb );
}

void downloadFile( const DownloadParams& params )
{
    Logs::Sensitive::info( "Downloading file: {}, url: {}...", PathUtils::pathToString( params.filePath ), params.url );

    WebServices::Request req = S3::downloadWithPresignedUrl( params.url, params.filePath, params.progressCb );
    if ( params.timeout )
        req.setTimeout( *params.timeout );
    if ( !params.parameters.empty() )
        req.setParameters( params.parameters );
    if ( !params.logName.empty() )
        req.setLogName( params.logName );
    if ( !params.token.empty() )
        req.setHeaders( { { "Authorization", "Basic " + params.token } } );

    auto postDownloadCallback = [params]( const WebServices::Response& resp )
    {
        Logs::Sensitive::debug( "Response: {}", resp.toString() );

        const auto parseRes = WebServices::parseResponseWithRequiredCode( resp, 200 );
        std::string error;
        if ( !parseRes )
        {
            // Our wrapper text is translated; the server error (parseRes.error()) stays English.
            error = fmt::format(
                f_tr( "Failed to download file {} from server, error: {}" ),
                PathUtils::pathToString( params.filePath.filename() ), parseRes.error() );

            Logs::Sensitive::error(
                "Download file: {}, url: {} failed, error: {}", PathUtils::pathToString( params.filePath ), params.url,
                parseRes.error() );
        }
        if ( params.postCollback )
            params.postCollback( error.empty() ? params.filePath : std::filesystem::path{}, error );
    };

    if ( !params.async )
    {
        // in wasm download never answers thread that sent it: only this wait gets its response
        const auto resp = WebServices::sendRequestAndWait(
            std::move( req ),
            { .timeoutMs = params.timeout.value_or( S3::cTimeout ), .downloadProgress = params.progressCb } );
        postDownloadCallback( resp );
    }
    else
    {
        WebServices::sendRequestAsync( std::move( req ), params.timeout, postDownloadCallback );
    }
}

MR::Expected<void> downloadFileSync( const DownloadParams& params )
{
    // a flag of the caller, set in code and by nothing else: asking the synchronous download to be
    // asynchronous is a mistake in that code, not an answer this function could return
    if ( params.async )
        MLHelpers::fatalError( "downloadFileSync is asked for an async download, url: " + params.url );

    // the callback of the caller is answered as well, so that one of them may be told both ways
    std::string error;
    DownloadParams waited = params;
    waited.postCollback = [&error, callerCallback = params.postCollback](
                              const std::filesystem::path& file, const std::string& errorMessage )
    {
        error = errorMessage;
        if ( callerCallback )
            callerCallback( file, errorMessage );
    };

    downloadFile( waited );

    if ( !error.empty() )
        return MR::unexpected( error );
    return {};
}

MR::Expected<void> downloadFile(
    const std::string& url, const std::filesystem::path& filePath, const std::string& token,
    MR::ProgressCallback progressCb, const std::optional<int> timeout )
{
    DownloadParams params;
    params.url = url;
    params.filePath = filePath;
    params.token = token;
    params.timeout = timeout;
    params.progressCb = progressCb;

    return downloadFileSync( params );
}

MR::Expected<CMSFileDownloadResult> downloadFileFromServerSync(
    const std::string& codeCMSId, const std::filesystem::path& folder, const std::string& fileName,
    const bool ignoreLock, const MR::ProgressCallback& progressCb )
{
    const auto res = downloadFilesFromServerSync( codeCMSId, folder, { fileName }, ignoreLock, progressCb );
    if ( !res )
        return MR::unexpected( res.error() );

    return res.value()[0];
}

void downloadFileFromServerAsync(
    const std::string& codeCMSId, const std::filesystem::path& folder, const std::string& filePathOnServer,
    const bool ignoreLock, const MR::ProgressCallback& progressCb, PostCMSDownloadCallback postCallback )
{
    if ( filePathOnServer.empty() )
    {
        if ( postCallback )
            postCallback( {}, "No file for downloading" );
        return;
    }

    downloadFilesFromServerAsync(
        codeCMSId, folder, { filePathOnServer }, ignoreLock,
        [postCallback = std::move( postCallback )]( const MR::Expected<std::vector<CMSFileDownloadResult>>& downloaded )
        {
            if ( !postCallback )
                return;
            if ( downloaded )
                postCallback( downloaded->front(), {} );
            else
                postCallback( {}, downloaded.error() );
        },
        progressCb );
}

void downloadFilesFromServerAsync(
    const std::string& codeCMSId, const std::filesystem::path& folder,
    const std::vector<std::string>& filePathsOnServer, const bool ignoreLock, PostCMSDownloadFilesCallback onDone,
    const MR::ProgressCallback& progressCb )
{
    if ( codeCMSId.empty() )
    {
        onDone( MR::unexpected( CASE_CMS_CODE_NOT_SET ) );
        return;
    }
    if ( filePathsOnServer.empty() )
    {
        onDone( MR::unexpected( "No files for downloading" ) );
        return;
    }

    // the urls too come back in a callback: asked for and waited on, they would be a synchronous request on the only
    // thread of the single threaded build; in wasm a worker of TaskManager calls it as well, and waits for nothing
    sGetS3FileDataAsync(
        codeCMSId, filePathsOnServer, ignoreLock, /*upload=*/false,
        [folder, filePathsOnServer, onDone = std::move( onDone ),
         progressCb]( const MR::Expected<std::vector<S3FileDataResult>>& urls )
        {
            if ( !urls )
            {
                onDone( MR::unexpected( sFailedToGetUrls( filePathsOnServer, urls.error() ) ) );
                return;
            }
            if ( !MR::reportProgress( progressCb, 0.f ) )
            {
                onDone( MR::unexpected( MR::stringOperationCanceled() ) );
                return;
            }
            sDownloadNextFileAsync(
                std::make_shared<DownloadFilesAsyncState>( DownloadFilesAsyncState{
                    .urls = *urls,
                    .results = sDownloadResults( folder, filePathsOnServer, *urls ),
                    .onDone = onDone,
                    .progressCb = progressCb } ),
                0 );
        } );
}

MR::Expected<std::vector<S3FileDataResult>> getFilesDataFromServer(
    const std::string& codeCMSId, const std::vector<std::string>& filePathsOnServer, const bool ignoreLock )
{
    // Based on copy-paste from next function, probably can be reused there.
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    std::vector<S3FileDataResult> dataForDownloading;
    if ( const auto resGetDataForDownloading =
             getS3FileData( sCmsFilesService( ignoreLock ), codeCMSId, filePathsOnServer, dataForDownloading, false );
         !resGetDataForDownloading )
        return MR::unexpected( sFailedToGetUrls( filePathsOnServer, resGetDataForDownloading.error() ) );
    return dataForDownloading;
}

CMSFileDownloadResult downloadResultOf( const std::filesystem::path& folder, const S3FileDataResult& url )
{
    CMSFileDownloadResult result;
    result.path = folder / PathUtils::stringToPath( url.filePath ).filename();
    result.cmsFile.name = url.filePath;
    result.cmsFile.uuid = url.uid;
    result.status = url.status.value_or( std::string{} );
    return result;
}

void getFilesDataFromServerAsync(
    const std::string& codeCMSId, const std::vector<std::string>& filePathsOnServer, const bool ignoreLock,
    OnFilesData onDone )
{
    if ( codeCMSId.empty() )
    {
        onDone( MR::unexpected( CASE_CMS_CODE_NOT_SET ) );
        return;
    }
    sGetS3FileDataAsync(
        codeCMSId, filePathsOnServer, ignoreLock, /*upload=*/false,
        [filePathsOnServer, onDone = std::move( onDone )]( const MR::Expected<std::vector<S3FileDataResult>>& urls )
        {
            if ( !urls )
            {
                onDone( MR::unexpected( sFailedToGetUrls( filePathsOnServer, urls.error() ) ) );
                return;
            }
            onDone( urls );
        } );
}

MR::Expected<std::vector<CMSFileDownloadResult>> downloadFilesFromServerSync(
    const std::string& codeCMSId, const std::filesystem::path& folder,
    const std::vector<std::string>& filePathsOnServer, const bool ignoreLock, const MR::ProgressCallback& progressCb )
{
    return downloadFilesFromServiceSync(
        sCmsFilesService( ignoreLock ), codeCMSId, folder, filePathsOnServer, progressCb );
}

MR::Expected<std::vector<CMSFileDownloadResult>> downloadFilesFromServiceSync(
    const CaseFilesService& service, const std::string& codeCMSId, const std::filesystem::path& folder,
    const std::vector<std::string>& filePathsOnServer, const MR::ProgressCallback& progressCb )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    if ( filePathsOnServer.size() < 1 )
        return MR::unexpected( "No files for downloading" );

    std::vector<S3FileDataResult> dataForDownloading;
    const auto resGetDataForDownloading =
        getS3FileData( service, codeCMSId, filePathsOnServer, dataForDownloading, false );
    if ( !resGetDataForDownloading )
    {
        return MR::unexpected(
            service.errorsForUser ? sFailedToGetUrls( filePathsOnServer, resGetDataForDownloading.error() )
                                  : resGetDataForDownloading.error() );
    }

    if ( !MR::reportProgress( progressCb, 0.f ) )
        return MR::unexpected( MR::stringOperationCanceled() );

    auto downloadResults = sDownloadResults( folder, filePathsOnServer, dataForDownloading );
    const auto countFiles = downloadResults.size();
    const float progressStep = 1.f / float( countFiles );
    for ( size_t index = 0; index < countFiles; ++index )
    {
        const auto progressEnd = float( index + 1 ) * progressStep;
        const auto resDownload = downloadFile(
            dataForDownloading[index].url, downloadResults[index].path, {},
            MR::subprogress( progressCb, float( index ) * progressStep, progressEnd ) );
        if ( !resDownload )
        {
            if ( service.errorsForUser )
                Logs::error( "{}", resDownload.error() );
            return MR::unexpected( resDownload.error() );
        }
        if ( !MR::reportProgress( progressCb, progressEnd ) )
            return MR::unexpected( MR::stringOperationCanceled() );
    }
    return downloadResults;
}

MR::Expected<CMSFileDownloadResult> downloadFileFromServerByUidSync(
    const std::string& codeCMSId, const std::filesystem::path& folder, const std::string& fileUid,
    const bool ignoreLock, const MR::ProgressCallback& progressCb )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    if ( fileUid.empty() )
        return MR::unexpected( "No file for downloading" );

    S3FileDataResult dataForDownloading;
    const auto resGetDataForDownloading = getS3FileDataByUid( codeCMSId, fileUid, ignoreLock );
    if ( !resGetDataForDownloading )
    {
        Logs::error( "{}", resGetDataForDownloading.error() );
        return MR::unexpected(
            fmt::format(
                f_tr( "Failed to download file {} from server, error: {}" ), fileUid,
                resGetDataForDownloading.error() ) );
    }
    dataForDownloading = *resGetDataForDownloading;

    if ( !MR::reportProgress( progressCb, 0.f ) )
        return MR::unexpected( MR::stringOperationCanceled() );

    const auto fileName = PathUtils::stringToPath( dataForDownloading.filePath ).filename();
    const std::filesystem::path filePath = folder / fileName;

    const auto resDownload = downloadFile( dataForDownloading.url, filePath, {}, progressCb );

    if ( !MR::reportProgress( progressCb, 1.f ) )
        return MR::unexpected( MR::stringOperationCanceled() );

    CMSFileDownloadResult downloadResult;
    downloadResult.path = filePath;
    downloadResult.cmsFile.name = dataForDownloading.filePath;
    downloadResult.cmsFile.uuid = dataForDownloading.uid;
    return downloadResult;
}

MR::Expected<void> deleteFileOnServerByUid( const std::string& codeCMSId, const std::string& fileUid )
{
    return deleteFilesOnServerByUid( codeCMSId, { fileUid } );
}

MR::Expected<void> deleteFilesOnServerByUid(
    const std::string& codeCMSId, const std::vector<std::string>& fileUids, const MR::ProgressCallback& progressCb )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    if ( fileUids.size() < 1 )
        return MR::unexpected( "No files for deleting" );

    const auto countFiles = fileUids.size();
    float progressStep = 1.f / countFiles;
    for ( int index = 0; index < countFiles; ++index )
    {
        const auto progressEnd = ( index + 1 ) * progressStep;
        const auto resDelete = deleteFile( codeCMSId, fileUids[index] );
        if ( !resDelete )
        {
            Logs::error( "{}", resDelete.error() );
            return MR::unexpected( resDelete.error() );
        }
        if ( !MR::reportProgress( progressCb, progressEnd ) )
            return MR::unexpected( MR::stringOperationCanceled() );
    }
    return {};
}

MR::Expected<void> deleteFileOnServer( const std::string& codeCMSId, const std::string& filePathOnServer )
{
    return deleteFilesOnServer( codeCMSId, { filePathOnServer } );
}

MR::Expected<void> deleteFilesOnServer(
    const std::string& codeCMSId, const std::vector<std::string>& filePathsOnServer )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    const auto countFiles = filePathsOnServer.size();

    Json::Value body;
    for ( auto index = 0; index < countFiles; ++index )
        body["filePaths"][index] = filePathsOnServer[index];

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/files" );
    req.setMethod( WebServices::Request::Method::Delete );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken.value() } } );
    req.setBody( body.toStyledString() );
    Logs::Sensitive::info( "Request: {}", body.toStyledString() );

    const auto resp = WebServices::sendRequestAndWait( std::move( req ), {} );

    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = WebServices::parseResponseWithRequiredCode( resp, 204 );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    return {};
}

MR::Expected<std::vector<CaseDataResult>> getCasesList(
    const std::string& searchText, const std::string& accountUid, const std::optional<int> pageSize )
{
    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    const auto& url = getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url );
    req.setParameters(
        { { "accountUids", accountUid },
          { "q", searchText },
          { "size", pageSize ? fmt::format( "{}", *pageSize ) : std::string() } } );
    req.setHeaders( { { "Authorization", "Bearer " + accessToken.value() } } );
    req.setMethod( WebServices::Request::Method::Get );
    req.setLogName( "CMS Get Cases List" );

    const auto resp = WebServices::sendRequestAndWait( std::move( req ), {} );
    Logs::Sensitive::debug( "{}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    std::vector<CaseDataResult> results;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        results, parseRes.value()["items"] );

    return results;
}

MR::Expected<std::vector<CaseDataResult>> getCasesByName( const std::string& caseName, const std::string& accountUid )
{
    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    const auto& url = getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url );
    req.setParameters( { { "accountUids", accountUid }, { "caseName", caseName } } );
    req.setHeaders( { { "Authorization", "Bearer " + accessToken.value() } } );
    req.setMethod( WebServices::Request::Method::Get );
    req.setLogName( "CMS Get Cases By Name" );

    const auto resp = WebServices::sendRequestAndWait( std::move( req ), {} );
    Logs::Sensitive::debug( "{}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    std::vector<CaseDataResult> results;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        results, parseRes.value()["items"] );

    return results;
}

MR::Expected<std::vector<CaseDataResult>> getCasesByExternalId(
    const std::string& externalId, const std::string& accountUid )
{
    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    const auto& url = getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url );
    req.setParameters( { { "accountUids", accountUid }, { "externalId", externalId } } );
    req.setHeaders( { { "Authorization", "Bearer " + accessToken.value() } } );
    req.setMethod( WebServices::Request::Method::Get );
    req.setLogName( "CMS Get Cases By ExternalId" );

    const auto resp = WebServices::sendRequestAndWait( std::move( req ), {} );
    Logs::Sensitive::debug( "{}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    std::vector<CaseDataResult> results;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        results, parseRes.value()["items"] );

    return results;
}

MR::Expected<CaseLockResult> lockCase( const std::string& codeCMSId )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/lock" );
    req.setMethod( WebServices::Request::Method::Post );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken.value() } } );
    req.setLogName( "CMS Lock Case" );

    const auto resp = WebServices::sendRequestAndWait( std::move( req ), {} );

    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    CaseLockResult result;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        result, parseRes.value() );

    return result;
}

MR::Expected<void> unlockCase( const std::string& codeCMSId )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/lock" );
    req.setMethod( WebServices::Request::Method::Delete );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken.value() } } );
    req.setLogName( "CMS Unlock Case" );

    const auto resp = WebServices::sendRequestAndWait( std::move( req ), {} );

    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = WebServices::parseResponseWithRequiredCode( resp, 204 );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    return {};
}

MR::Expected<CaseLockResult> getLockCaseInfo( const std::string& codeCMSId )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/lock" );
    req.setMethod( WebServices::Request::Method::Get );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken.value() } } );

    const auto resp = WebServices::sendRequestAndWait( std::move( req ), {} );

    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    CaseLockResult result;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        result, parseRes.value() );

    return result;
}

void findSyncingCasesAsync( std::function<void( const MR::Expected<std::vector<std::string>>& codes )> onDone )
{
    // token of session comes as parameter: renewed without waiting in wasm, on worker of request on desktop
    sendRequestWithoutWaiting(
        []( const std::string& accessToken ) -> MR::Expected<WebServices::Request>
        {
            WebServices::Request req( getEnvironment().webCaseManagementServiceUrl + "/syncing" );
            req.setMethod( WebServices::Request::Method::Get );
            req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
            req.setLogName( "CMS Syncing Cases" );
            return req;
        },
        {},
        [onDone = std::move( onDone )]( const WebServices::Response& resp )
        {
            const auto answer = parseResponsePayloadWithRequiredCode( resp, 200 );
            if ( !answer )
            {
                onDone( MR::unexpected( answer.error() ) );
                return;
            }
            if ( !answer->isObject() || !( *answer )["items"].isArray() )
            {
                Logs::Sensitive::warn( "CMS answered syncing cases with no list: {}", answer->toStyledString() );
                onDone( MR::unexpected( std::string( "CMS answered syncing cases with no list" ) ) );
                return;
            }
            std::vector<std::string> codes;
            for ( const auto& item : ( *answer )["items"] )
                if ( item.isObject() && item["code"].isString() )
                    codes.push_back( item["code"].asString() );
            onDone( codes );
        } );
}

MR::Expected<void> revisionApprove(
    const std::string& codeCMSId, const std::string& revisionName, const std::string& revisionUid )
{
    return sRevisionEvent( codeCMSId, revisionName, revisionUid, "approve", "CMS Revision Approve" );
}

void revisionApproveAsync(
    const std::string& codeCMSId, const std::string& revisionName, const std::string& revisionUid,
    std::function<void( const MR::Expected<void>& saved )> onDone )
{
    sRevisionEventAsync( codeCMSId, revisionName, revisionUid, "approve", "CMS Revision Approve", std::move( onDone ) );
}

MR::Expected<void> revisionReject(
    const std::string& codeCMSId, const std::string& revisionName, const std::string& revisionUid )
{
    return sRevisionEvent( codeCMSId, revisionName, revisionUid, "reject", "CMS Revision Reject" );
}

void revisionRejectAsync(
    const std::string& codeCMSId, const std::string& revisionName, const std::string& revisionUid,
    std::function<void( const MR::Expected<void>& saved )> onDone )
{
    sRevisionEventAsync( codeCMSId, revisionName, revisionUid, "reject", "CMS Revision Reject", std::move( onDone ) );
}

MR::Expected<std::string> generatePublicToken( const std::string& codeCMSId )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    Json::Value body;
    body["code"] = codeCMSId;

    const auto& url = WebServices::getEnvironment().webApiUrl;
    WebServices::Request req( url + "/tokens/cases/" + codeCMSId );
    req.setMethod( WebServices::Request::Method::Post );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken.value() } } );
    req.setBody( body.toStyledString() );
    req.setLogName( "Generate Public Token" );

    const auto resp = WebServices::sendRequestAndWait( std::move( req ), {} );

    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    std::string result = parseRes.value()["token"].asString();
    //    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
    //        result, parseRes.value() );

    return result;
}

const char* getMeteredActionName( const MeteredAction action )
{
    switch ( action )
    {
    case MeteredAction::AI_ARTICULATION:
    case MeteredAction::AI_ARTICULATION_GL:
        return _t( "AI Articulation" );
    case MeteredAction::AI_SEGMENTATION:
    case MeteredAction::AI_SEGMENTATION_GL:
        return _t( "AI Segmentation" );
    case MeteredAction::AI_CBCT_SEGMENTATION:
        return _t( "AI CBCT Segmentation" );
    case MeteredAction::AI_FINAL_POSITION:
        return _t( "AI Final Position" );
    }
    MLHelpers::fatalError( "Metered action is not supported" );
}

MR::Expected<CaseMeteredActionResult> performMeteredAction( const std::string& codeCMSId, const MeteredAction action )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    Json::Value body;
    body["action"] = MLHelpers::JsonReflection::serializeObject( action );

    const auto& url = getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/metered-actions" );
    req.setMethod( WebServices::Request::Method::Post );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken.value() } } );
    req.setBody( body.toStyledString() );
    req.setLogName( "Perform Metered Action" );

    // waited for on the worker of an AI step: a synchronous request would run as a synchronous XHR on the browser's
    // thread in wasm, and hang for good when the network drops. A minute, not the 10 s default: a slow charge is
    // still a charge
    const auto resp = WebServices::sendRequestAndWait( std::move( req ), { .timeoutMs = 60000 } );

    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
    {
        Logs::error(
            "Metered action {} failed for case {}: {}", MLHelpers::JsonReflection::serializeObject( action ).asString(),
            codeCMSId, parseRes.error() );

        return MR::unexpected(
            fmt::format(
                f_tr( "Failed to update info about operation \"{}\" for case {}, error: {}" ),
                s_tr( getMeteredActionName( action ) ), codeCMSId, parseRes.error() ) );
    }

    CaseMeteredActionResult result;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        result, parseRes.value() );

    return result;
}

MR::Expected<CaseMeteredActionResult> chargeMeteredAction( const std::string& codeCMSId, const MeteredAction action )
{
    const auto res = performMeteredAction( codeCMSId, action );
    if ( res )
    {
        for ( const auto& charge : res->billing.charges )
        {
            Logs::info(
                "CMS metered action charge: action={}, charged={}, balanceAfter={}",
                MLHelpers::JsonReflection::serializeObject( charge.action ).asString(), charge.chargedCredits,
                charge.balanceAfter );
        }

        // waited for here, a worker's thread: a charge may take a permission away, and the work goes on after it
        WebServices::WebAuthorization::instance().updatePermissionsSync();
    }
    return res;
}

} // namespace WebServices
