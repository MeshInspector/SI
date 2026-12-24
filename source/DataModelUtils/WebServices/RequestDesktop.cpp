#ifndef __EMSCRIPTEN__

#include "RequestSending.h"

#include "../MainThread.h"
#include "../Threading.h"
#include "WebAuthorization.h"

#include "Utils/FatalErrors.h"
#include "Utils/PathUtils.h"
#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRIOParsing.h"
#include "MRMesh/MRProgressCallback.h"

#ifdef _MSC_VER
#pragma warning( push, 0 )
#endif
#include <cpr/cpr.h>
#ifdef _MSC_VER
#pragma warning( pop )
#endif

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

// Follows desktop sending of MeshLib 512737662, source/MRViewer/MRWebRequest.cpp: compare on update of submodule.
// Log on server gets failures only

namespace
{

cpr::Parameters sParameters( const std::unordered_map<std::string, std::string>& parameters )
{
    cpr::Parameters converted;
    for ( const auto& [key, value] : parameters )
        converted.Add( { key, value } );
    return converted;
}

cpr::Header sHeaders( const std::unordered_map<std::string, std::string>& headers )
{
    cpr::Header converted;
    for ( const auto& [key, value] : headers )
        converted[key] = value;
    return converted;
}

// Names request in log
struct RequestLabel
{
    std::string logName;
    std::string url;
    bool ofWebLog = false;
};

void sLogFailure( const RequestLabel& label, const std::string& failure )
{
    const auto target = label.ofWebLog ? Logs::Target::FileOnly : Logs::Target::FileAndWeb;
    Logs::Sensitive::warn( target, "WebResponse {}: {}, {}", label.logName, failure, label.url );
}

MR::Expected<std::string> sReadInput( const RequestLabel& label, const std::filesystem::path& inputPath )
{
    const auto path = PathUtils::pathToString( inputPath );
    std::ifstream input( inputPath, std::ios::binary );
    if ( !input.good() )
    {
        sLogFailure( label, "cannot open input file " + path );
        return MR::unexpected( fmt::format( f_tr( "Cannot open file {}" ), path ) );
    }
    auto content = MR::readString( input );
    if ( !content )
    {
        sLogFailure( label, "cannot read input file " + path );
        return MR::unexpected( fmt::format( f_tr( "Cannot read file {}" ), path ) );
    }
    return content;
}

void sSetAddress( cpr::Session& session, const std::string& url, const int timeoutMs )
{
    session.SetUrl( url );
    session.SetTimeout( cpr::Timeout{ timeoutMs } );
#ifdef _WIN32
    if ( url.starts_with( "https" ) )
    {
        // firewall that hides revocation server fails request otherwise: CRYPT_E_NO_REVOCATION_CHECK
        cpr::SslOptions sslOptions;
        sslOptions.SetOption( cpr::ssl::NoRevoke{ true } );
        session.SetSslOptions( sslOptions );
    }
#endif
}

// Asked only while transfer goes on: false stops it
bool sReportProgress( const MR::ProgressCallback& progressCb, const cpr::cpr_off_t now, const cpr::cpr_off_t total )
{
    return now >= total || MR::reportProgress( progressCb, float( now ) / float( total ) );
}

void sSetProgress(
    cpr::Session& session, const MR::ProgressCallback& uploadProgress, const MR::ProgressCallback& downloadProgress )
{
    if ( !uploadProgress && !downloadProgress )
        return;
    session.SetProgressCallback(
        cpr::ProgressCallback{ [uploadProgress, downloadProgress](
                                   const cpr::cpr_off_t downloadTotal, const cpr::cpr_off_t downloadNow,
                                   const cpr::cpr_off_t uploadTotal, const cpr::cpr_off_t uploadNow, const intptr_t )
                               {
                                   return sReportProgress( downloadProgress, downloadNow, downloadTotal ) &&
                                       sReportProgress( uploadProgress, uploadNow, uploadTotal );
                               } } );
}

cpr::Response sSendByMethod( cpr::Session& session, const WebServices::Request::Method method )
{
    switch ( method )
    {
    case WebServices::Request::Method::Get:
        return session.Get();
    case WebServices::Request::Method::Post:
        return session.Post();
    case WebServices::Request::Method::Patch:
        return session.Patch();
    case WebServices::Request::Method::Put:
        return session.Put();
    case WebServices::Request::Method::Delete:
        return session.Delete();
    }
    MLHelpers::fatalError( "Unknown method of request" );
}

WebServices::Response sSendAndLog(
    cpr::Session& session, const RequestLabel& label, const WebServices::Request::Method method )
{
    Logs::Sensitive::info( Logs::Target::FileOnly, "WebRequest  {}: {}", label.logName, label.url );
    auto answer = sSendByMethod( session, method );

    // one that caller stopped by its progress has not failed; file that cannot be written is told by who writes it
    const bool stopped =
        answer.error.code == cpr::ErrorCode::ABORTED_BY_CALLBACK || answer.error.code == cpr::ErrorCode::WRITE_ERROR;
    // code comes before body: transfer cut short has good code and error
    const bool failed = answer.status_code == 0 || answer.status_code >= 400 || answer.error;
    if ( failed && !stopped )
        sLogFailure( label, fmt::format( "{} {}", answer.status_code, answer.error.message ) );
    else
        Logs::Sensitive::info( Logs::Target::FileOnly, "WebResponse {}: {}", label.logName, answer.status_code );

    return {
        .url = label.url,
        .code = static_cast<int>( answer.status_code ),
        .text = std::move( answer.text ),
        .error = std::move( answer.error.message ) };
}

// Body of response goes to file
WebServices::Response sDownload(
    cpr::Session& session, const RequestLabel& label, const WebServices::Request::Method method,
    const std::filesystem::path& outputPath )
{
    const auto path = PathUtils::pathToString( outputPath );
    std::ofstream output( outputPath, std::ios::binary );
    if ( !output.good() )
    {
        sLogFailure( label, "cannot create output file " + path );
        return {
            .url = label.url, .error = fmt::format( f_tr( "Cannot create file {}" ), path ), .localFileFailed = true };
    }
    session.SetWriteCallback(
        cpr::WriteCallback{ [&output]( const std::string_view chunk, const intptr_t )
                            {
                                output << chunk;
                                return output.good(); // false stops transfer
                            } } );
    auto response = sSendAndLog( session, label, method );
    // closing writes the rest of buffer, so it is looked at after
    output.close();
    if ( !output.good() )
    {
        sLogFailure( label, "cannot write output file " + path );
        response = {
            .url = label.url, .error = fmt::format( f_tr( "Cannot write file {}" ), path ), .localFileFailed = true };
    }
    return response;
}

WebServices::Response sMakeAndSend(
    const std::function<MR::Expected<WebServices::Request>()>& makeRequest,
    const WebServices::RequestWaitSettings& settings )
{
    auto request = makeRequest();
    if ( !request )
        return { .error = request.error() };
    // making it may have taken a while, token renewed: charge is not sent when nobody takes its answer
    if ( ( Threading::stopRequested() && !settings.sentAtExit ) || settings.canceled() )
        return { .error = MR::stringOperationCanceled() };
    return WebServices::sendRequestAndWait( std::move( *request ), settings );
}

} // namespace

namespace WebServices
{

void Request::send_( ResponseCallback onResponse, const bool async )
{
    if ( async )
        MLHelpers::fatalError( "Desktop sends no asynchronous request: worker waits for it (runInBackground)" );

    const Request sent = std::exchange( *this, Request{} );
    const RequestLabel label{ .logName = sent.logName_, .url = sent.url_, .ofWebLog = sent.ofWebLog_ };
    if ( sent.url_.empty() )
    {
        sLogFailure( label, "url is not specified" );
        return;
    }

    cpr::Session session;
    sSetAddress( session, sent.url_, sent.timeoutMs_ );
    session.SetHeader( sHeaders( sent.headers_ ) );
    session.SetParameters( sParameters( sent.parameters_ ) );
    sSetProgress( session, sent.uploadProgress_, sent.downloadProgress_ );

    MR::Expected<std::string> body = sent.body_;
    if ( !sent.inputPath_.empty() )
        body = sReadInput( label, sent.inputPath_ );

    Response response{ .url = sent.url_ };
    if ( !body )
    {
        response.error = body.error();
        response.localFileFailed = true;
    }
    else
    {
        session.SetBody( cpr::Body( std::move( *body ) ) );
        response = sent.outputPath_.empty() ? sSendAndLog( session, label, sent.method_ )
                                            : sDownload( session, label, sent.method_, sent.outputPath_ );
    }
    if ( onResponse )
        onResponse( response );
}

Response sendRequestAndWait( Request request, const RequestWaitSettings& settings )
{
    // said, so that log shows what is left to move off main thread
    if ( Threading::MainThread::drawsWindow() && Threading::isMainThread() )
        Logs::warn( "sendRequestAndWait on the main thread of the window: it stands still till the response" );

    if ( settings.timeoutMs )
        request.setTimeout( *settings.timeoutMs );
    if ( settings.downloadProgress )
        request.setDownloadProgressCallback( Threading::stoppable( settings.downloadProgress ) );

    Response response{ .error = _tr( "The request got no response" ) };
    request.send_( [&response]( const Response& received ) { response = received; }, false );
    return response;
}

void sendRequestAsync(
    Request request, const std::optional<int> timeoutMs, std::function<void( const Response& response )> onResponse )
{
    sendRequestWithoutWaiting(
        std::move( request ), { .timeoutMs = timeoutMs, .wakeViewer = false }, std::move( onResponse ) );
}

void sendRequestWithoutWaiting(
    std::function<MR::Expected<Request>()> makeRequest, RequestWaitSettings settings,
    std::function<void( const Response& response )> onResponse )
{
    // not runInBackground: it drops work once application is ending, sentAtExit or not
    Threading::runInBackgroundImpl(
        [makeRequest = std::move( makeRequest ), settings = std::move( settings ),
         onResponse = std::move( onResponse )]()
        {
            if ( Threading::stopRequested() && !settings.sentAtExit )
                return;
            auto response = sMakeAndSend( makeRequest, settings );
            if ( Threading::stopRequested() )
                return;
            // before response is posted: viewer draws frame first and runs command after
            if ( !settings.wakeViewer )
                Threading::notifyOwnEvent();
            Threading::MainThread::post(
                [onResponse, response = std::move( response )]()
                {
                    if ( onResponse )
                        onResponse( response );
                } );
        } );
}

void sendRequestWithoutWaiting(
    std::function<MR::Expected<Request>( const std::string& accessToken )> makeRequest, RequestWaitSettings settings,
    std::function<void( const Response& response )> onResponse )
{
    sendRequestWithoutWaiting(
        [makeRequest = std::move( makeRequest )]() -> MR::Expected<Request>
        {
            const auto accessToken = WebAuthorization::instance().getAccessTokenRefreshIfNeeded();
            if ( !accessToken )
                return MR::unexpected( accessToken.error() );
            return makeRequest( *accessToken );
        },
        std::move( settings ), std::move( onResponse ) );
}

void sendRequestWithoutWaiting(
    Request request, RequestWaitSettings settings, std::function<void( const Response& response )> onResponse )
{
    // shared: std::function must be copyable; it is called once
    auto made = std::make_shared<Request>( std::move( request ) );
    sendRequestWithoutWaiting(
        [made]() -> MR::Expected<Request> { return std::move( *made ); }, std::move( settings ),
        std::move( onResponse ) );
}

} // namespace WebServices

#endif // __EMSCRIPTEN__
