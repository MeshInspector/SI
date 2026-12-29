#pragma once

#include "../exports.h"

#include "Response.h"

#include "MRMesh/MRMeshFwd.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>

namespace WebServices
{

struct RequestWaitSettings;

// Request to server: what is sent, where and how long answer is waited for. Sent by functions of RequestSending.h
class DATAMODELUTILS_CLASS Request
{
public:
    enum class Method
    {
        Get,
        Post,
        Patch,
        Put,
        Delete,
    };

    Request() = default;
    DATAMODELUTILS_API explicit Request( std::string url );

    DATAMODELUTILS_API void setMethod( const Method method );
    DATAMODELUTILS_API void setTimeout( const int timeoutMs );
    // Query of url
    DATAMODELUTILS_API void setParameters( std::unordered_map<std::string, std::string> parameters );
    // Replaces all headers set before
    DATAMODELUTILS_API void setHeaders( std::unordered_map<std::string, std::string> headers );
    DATAMODELUTILS_API const std::unordered_map<std::string, std::string>& getHeaders() const;
    DATAMODELUTILS_API void setBody( std::string body );
    // File sent as body
    DATAMODELUTILS_API void setInputPath( std::filesystem::path inputPath );
    // File body of response is written to, its text is empty then
    DATAMODELUTILS_API void setOutputPath( std::filesystem::path outputPath );
    // In wasm not called for request with output path
    DATAMODELUTILS_API void setUploadProgressCallback( MR::ProgressCallback callback );
    DATAMODELUTILS_API void setDownloadProgressCallback( MR::ProgressCallback callback );
    DATAMODELUTILS_API void setLogName( std::string logName );
    // Request of web log itself: its failure is not written to web log, or that would never run empty. No use in wasm,
    // where MeshLib writes about requests, past web log
    DATAMODELUTILS_API void setOfWebLog( const bool ofWebLog );
private:
    friend DATAMODELUTILS_API Response sendRequestAndWait( Request request, const RequestWaitSettings& settings );
    friend DATAMODELUTILS_API void sendRequestAsync(
        Request request, const std::optional<int> timeoutMs,
        std::function<void( const Response& response )> onResponse );

    // Hands data of request over: it is empty after. No response comes for request without url
    void send_( ResponseCallback onResponse, const bool async );

    Method method_ = Method::Get;
    std::string url_;
    std::string logName_;
    bool ofWebLog_ = false;
    int timeoutMs_ = 10000;
    std::unordered_map<std::string, std::string> parameters_;
    std::unordered_map<std::string, std::string> headers_;
    std::string body_;
    std::filesystem::path inputPath_;
    std::filesystem::path outputPath_;
    MR::ProgressCallback uploadProgress_;
    MR::ProgressCallback downloadProgress_;
};

} // namespace WebServices
