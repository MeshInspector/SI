#include "Request.h"

#include <utility>

namespace WebServices
{

Request::Request( std::string url ) : url_( std::move( url ) )
{}

void Request::setMethod( const Method method )
{
    method_ = method;
}

void Request::setTimeout( const int timeoutMs )
{
    timeoutMs_ = timeoutMs;
}

void Request::setParameters( std::unordered_map<std::string, std::string> parameters )
{
    parameters_ = std::move( parameters );
}

void Request::setHeaders( std::unordered_map<std::string, std::string> headers )
{
    headers_ = std::move( headers );
}

const std::unordered_map<std::string, std::string>& Request::getHeaders() const
{
    return headers_;
}

void Request::setBody( std::string body )
{
    body_ = std::move( body );
}

void Request::setInputPath( std::filesystem::path inputPath )
{
    inputPath_ = std::move( inputPath );
}

void Request::setOutputPath( std::filesystem::path outputPath )
{
    outputPath_ = std::move( outputPath );
}

void Request::setUploadProgressCallback( MR::ProgressCallback callback )
{
    uploadProgress_ = std::move( callback );
}

void Request::setDownloadProgressCallback( MR::ProgressCallback callback )
{
    downloadProgress_ = std::move( callback );
}

void Request::setLogName( std::string logName )
{
    logName_ = std::move( logName );
}

void Request::setOfWebLog( const bool ofWebLog )
{
    ofWebLog_ = ofWebLog;
}

} // namespace WebServices
