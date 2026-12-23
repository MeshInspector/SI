#include "PatientServiceCommunication.h"

#include "RequestedFilesOrder.h"
#include "WebAuthorization.h"
#include "WebRequestFuture.h"
#include "WebSettings.h"

#include "Utils/SensitiveLogger.h"

#include "MRViewer/MRWebRequest.h"

namespace
{

// The urls take the first 5% of the progress of an upload, the files the rest
constexpr float cUploadUrlsProgress = 0.05f;

struct S3FileDataResults
{
    std::string tokenId;
    std::vector<WebServices::S3FileDataResult> caseFileUrls;
    MLHELPERS_REFLECTED((tokenId)(caseFileUrls))
};

struct S3FileDataCompleteResults
{
    std::string tokenId;
    std::vector<std::string> filePaths;
    MLHELPERS_REFLECTED((tokenId)(filePaths))
};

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

// The request for the urls to upload the files of the patient's preview to
MR::WebRequest sUploadUrlsRequest(
    const std::string& accessToken, const std::string& codeCMSId, const std::vector<std::string>& filePathsOnServer,
    const WebServices::PatientService::UploadRevisionInfo& revision )
{
    Json::Value body;
    for ( size_t index = 0; index < filePathsOnServer.size(); ++index )
        body["filePaths"][Json::ArrayIndex( index )] = filePathsOnServer[index];

    // Both are optional for the service: an empty field is dropped rather than sent as an empty string.
    if ( !revision.uid.empty() )
        body["revisionUid"] = revision.uid;
    if ( !revision.name.empty() )
        body["revisionName"] = revision.name;

    MR::WebRequest req(
        WebServices::getEnvironment().webApiUrl + std::format( "/viewer/cases/{}/files/upload-urls", codeCMSId ) );
    req.setMethod( MR::WebRequest::Method::Post );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
    req.setBody( body.toStyledString() );
    Logs::Sensitive::info( "Request: {}", body.toStyledString() );
    return req;
}

// The urls of the answer, in the order the files were asked for, and the token the completion is to name
MR::Expected<S3FileDataResults> sParseUploadUrls(
    const WebServices::Response& resp, const std::vector<std::string>& filePathsOnServer )
{
    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    S3FileDataResults res;
    MLHelpers::JsonReflection::deserializeObject<
        MLHelpers::JsonReflection::Flags::allowUnusedItems | MLHelpers::JsonReflection::Flags::allowMissingItems>(
        res, parseRes.value() );

    auto orderedCaseFileUrls = WebServices::orderByRequestedFilePaths( res.caseFileUrls, filePathsOnServer );
    if ( !orderedCaseFileUrls )
        return MR::unexpected( orderedCaseFileUrls.error() );

    res.caseFileUrls = std::move( *orderedCaseFileUrls );
    return res;
}

MR::Expected<S3FileDataResults> sGetS3FileDataToUpload(
    const std::string& codeCMSId, const std::vector<std::string>& filePathsOnServer,
    const WebServices::PatientService::UploadRevisionInfo& revision )
{
    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );
    return sParseUploadUrls(
        WebServices::sendRequestAndWait(
            sUploadUrlsRequest( *accessToken, codeCMSId, filePathsOnServer, revision ), {} ),
        filePathsOnServer );
}

// The same without waiting: @p onDone gets the urls on the main thread
void sGetS3FileDataToUploadAsync(
    const std::string& codeCMSId, const std::vector<std::string>& filePathsOnServer,
    const WebServices::PatientService::UploadRevisionInfo& revision,
    std::function<void( const MR::Expected<S3FileDataResults>& urls )> onDone )
{
    WebServices::sendRequestWithoutWaiting(
        [codeCMSId, filePathsOnServer, revision]( const std::string& accessToken ) -> MR::Expected<MR::WebRequest>
        { return sUploadUrlsRequest( accessToken, codeCMSId, filePathsOnServer, revision ); }, {},
        [onDone = std::move( onDone ), filePathsOnServer]( const WebServices::Response& resp )
        { onDone( sParseUploadUrls( resp, filePathsOnServer ) ); } );
}

// The request telling the service the files are in place
MR::WebRequest sUploadCompleteRequest(
    const std::string& accessToken, const std::string& codeCMSId, const S3FileDataResults& uploadData )
{
    S3FileDataCompleteResults completeData;
    completeData.tokenId = uploadData.tokenId;
    for ( const auto& serverPaths : uploadData.caseFileUrls )
        completeData.filePaths.push_back( serverPaths.filePath );

    const Json::Value body =
        MLHelpers::JsonReflection::serializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>( completeData );

    MR::WebRequest req(
        WebServices::getEnvironment().webApiUrl + std::format( "/viewer/cases/{}/files/upload-complete", codeCMSId ) );
    req.setMethod( MR::WebRequest::Method::Post );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
    req.setBody( body.toStyledString() );
    return req;
}

// The public token and the link to the patient viewer the completion answers with
MR::Expected<WebServices::PatientService::UploadedPreview> sParseUploadComplete( const WebServices::Response& resp )
{
    Logs::Sensitive::debug( "{}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    // link is built by server only: an answer without one has nothing to share
    const Json::Value& answer = parseRes.value();
    const Json::Value& link = answer["patientViewerLink"];
    if ( !link.isString() || link.asString().empty() )
    {
        Logs::error( "Upload complete: the answer has no patientViewerLink" );
        return MR::unexpected(
            std::string( _t( "The server gave no link to the patient viewer. Try again later or contact support." ) ) );
    }
    return WebServices::PatientService::UploadedPreview{
        .publicToken = answer["publicToken"].asString(), .patientViewerLink = link.asString() };
}

MR::Expected<WebServices::PatientService::UploadedPreview> sUploadComplete(
    const std::string& codeCMSId, const S3FileDataResults& uploadData )
{
    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );
    return sParseUploadComplete(
        WebServices::sendRequestAndWait( sUploadCompleteRequest( *accessToken, codeCMSId, uploadData ), {} ) );
}

// The same without waiting: @p onDone gets the answer on the main thread
void sUploadCompleteAsync(
    const std::string& codeCMSId, const S3FileDataResults& uploadData,
    WebServices::PatientService::PostUploadFilesCallback onDone )
{
    WebServices::sendRequestWithoutWaiting(
        [codeCMSId, uploadData]( const std::string& accessToken ) -> MR::Expected<MR::WebRequest>
        { return sUploadCompleteRequest( accessToken, codeCMSId, uploadData ); }, {},
        [onDone = std::move( onDone )]( const WebServices::Response& resp )
        { onDone( sParseUploadComplete( resp ) ); } );
}

// Where each file goes on the service: its own name unless the caller gave another
std::vector<std::string> sFileNamesOnServer( const std::vector<WebServices::UploadFileData>& filesData )
{
    std::vector<std::string> fileNames;
    for ( const auto& fileData : filesData )
    {
        if ( fileData.pathOnServer.empty() )
            fileNames.push_back( PathUtils::pathToString( fileData.path.filename() ) );
        else
            fileNames.push_back( fileData.pathOnServer );
    }
    return fileNames;
}

struct UploadFilesAsyncState
{
    std::string codeCMSId;
    std::vector<WebServices::UploadFileData> filesData;
    S3FileDataResults urls;
    WebServices::PatientService::PostUploadFilesCallback onDone;
    MR::ProgressCallback progressCb;
};

// One file after another, as the synchronous upload goes: the callback of each starts the next, and the last one
// tells the service they are all in place, which answers with the public token and the link
void sUploadNextFileAsync( const std::shared_ptr<UploadFilesAsyncState>& state, const size_t index )
{
    if ( index == state->filesData.size() )
    {
        sUploadCompleteAsync(
            state->codeCMSId, state->urls,
            [state]( const MR::Expected<WebServices::PatientService::UploadedPreview>& uploaded )
            {
                if ( !uploaded )
                    Logs::error( "{}", uploaded.error() );
                state->onDone( uploaded );
            } );
        return;
    }

    const float step = ( 1.f - cUploadUrlsProgress ) / float( state->filesData.size() );
    const float progressStart = cUploadUrlsProgress + float( index ) * step;
    const float progressEnd = progressStart + step;
    WebServices::uploadFileAsync(
        state->filesData[index].path, state->urls.caseFileUrls[index].url,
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

MR::WebRequest sFilesDataRequest( const std::string& codeCMSId, const std::string& publicToken )
{
    MR::WebRequest req(
        WebServices::getEnvironment().webApiUrl + std::format( "/viewer/cases/{}/files/download-url", codeCMSId ) );
    req.setMethod( MR::WebRequest::Method::Get );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + publicToken } } );
    return req;
}

MR::Expected<std::vector<WebServices::PatientService::FileData>> sParseFilesData( const WebServices::Response& resp )
{
    Logs::Sensitive::info( "Response: {}", resp.toString() );

    // the public token comes from the link, so a refusal here is about the link rather than the user
    switch ( resp.code )
    {
    case 0:
        return MR::unexpected(
            _t( "Could not reach the server. Check your internet connection and try opening the link again." ) );
    case 401:
    case 403:
        return MR::unexpected(
            _t( "This link has most likely expired. It may also have been revoked, or it may not give access to "
                "this case. Ask your doctor to send you a new link." ) );
    case 404:
        return MR::unexpected(
            _t( "The case was not found. The link may be incomplete or mistyped, or the case may have been "
                "removed. Check the link or ask your doctor to send you a new one." ) );
    }

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    std::vector<WebServices::PatientService::FileData> res;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        res, parseRes.value()["caseFileUrls"] );
    return res;
}

} // namespace

namespace WebServices
{

namespace PatientService
{

MR::Expected<UploadedPreview> uploadFile(
    const std::string& codeCMSId, const UploadFileData& fileData, const UploadRevisionInfo& revision,
    const MR::ProgressCallback& progressCb )
{
    const auto result = WebServices::PatientService::uploadFiles( codeCMSId, { fileData }, revision, progressCb );
    if ( !result )
        return MR::unexpected( result.error() );

    return result.value();
}

MR::Expected<UploadedPreview> uploadFiles(
    const std::string& codeCMSId, const std::vector<UploadFileData>& filesData, const UploadRevisionInfo& revision,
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
    const auto fileNames = sFileNamesOnServer( filesData );

    auto resGetDataForUploading = sGetS3FileDataToUpload( codeCMSId, fileNames, revision );
    if ( !resGetDataForUploading )
    {
        Logs::error( "{}", resGetDataForUploading.error() );
        return MR::unexpected( resGetDataForUploading.error() );
    }

    if ( !MR::reportProgress( progressCb, progressEnd ) )
        return MR::unexpected( MR::stringOperationCanceled() );

    const S3FileDataResults dataForUploading = std::move( resGetDataForUploading.value() );

    progressStart = progressEnd;
    float progressStep = ( 1.f - progressStart ) / countFiles;
    for ( auto index = 0; index < countFiles; ++index )
    {
        progressEnd = progressStart + progressStep;
        const auto resUpload = WebServices::uploadFile(
            filesData[index].path, dataForUploading.caseFileUrls[index].url,
            MR::subprogress( progressCb, progressStart, progressEnd ) );
        if ( !resUpload )
        {
            Logs::error( "{}", resUpload.error() );
            return MR::unexpected( resUpload.error() );
        }
        if ( !MR::reportProgress( progressCb, progressEnd ) )
            return MR::unexpected( MR::stringOperationCanceled() );
        progressStart = progressEnd;
    }

    const auto resCompleted = sUploadComplete( codeCMSId, dataForUploading );
    if ( !resCompleted )
    {
        Logs::error( "{}", resCompleted.error() );
        return MR::unexpected( resCompleted.error() );
    }

    return resCompleted.value();
}

void uploadFilesAsync(
    const std::string& codeCMSId, const std::vector<UploadFileData>& filesData, const UploadRevisionInfo& revision,
    PostUploadFilesCallback onDone, const MR::ProgressCallback& progressCb )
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

    // the urls, each file and the completion come back in callbacks: waited for, they would be synchronous requests
    // on the only thread of the single threaded build
    sGetS3FileDataToUploadAsync(
        codeCMSId, sFileNamesOnServer( filesData ), revision,
        [codeCMSId, filesData, onDone = std::move( onDone ), progressCb]( const MR::Expected<S3FileDataResults>& urls )
        {
            if ( !urls )
            {
                Logs::error( "Urls of the upload to the Patient Service were not received: {}", urls.error() );
                onDone( MR::unexpected( urls.error() ) );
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
                    .filesData = filesData,
                    .urls = *urls,
                    .onDone = onDone,
                    .progressCb = progressCb } ),
                0 );
        } );
}

MR::Expected<std::vector<FileData>> getFilesData( const std::string& codeCMSId, const std::string& publicToken )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );
    return sParseFilesData( WebServices::sendRequestAndWait( sFilesDataRequest( codeCMSId, publicToken ), {} ) );
}

void getFilesDataAsync(
    const std::string& codeCMSId, const std::string& publicToken,
    std::function<void( const MR::Expected<std::vector<FileData>>& files )> onDone )
{
    if ( codeCMSId.empty() )
    {
        onDone( MR::unexpected( CASE_CMS_CODE_NOT_SET ) );
        return;
    }
    auto req = sFilesDataRequest( codeCMSId, publicToken );
    req.setAsync( true );
    req.send( fromJsonCallback( [onDone = std::move( onDone )]( const WebServices::Response& resp )
                                { onDone( sParseFilesData( resp ) ); } ) );
}

} // namespace PatientService

} // namespace WebServices
