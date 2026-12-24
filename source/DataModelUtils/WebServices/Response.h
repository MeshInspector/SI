#pragma once

#include "../exports.h"

#include <json/forwards.h>

#include <functional>
#include <string>

namespace WebServices
{

// What server answered to request, or why it did not
struct Response
{
    std::string url;
    int code = 0; // HTTP code; 0 - there was no answer
    std::string text;
    std::string error; // of transport; wasm puts status text of answer here
    // wait was given up, request itself goes on and may still write its output file
    bool requestStillRunning = false;
    // Desktop: file of request was not opened, read or written; trying again does not help
    bool localFileFailed = false;

    // Json for log: Logs::Sensitive masks personal data by its fields
    DATAMODELUTILS_API std::string toString() const;
};

using ResponseCallback = std::function<void( const Response& response )>;

// MR::WebRequest hands response over as json: field that is missing or null is left empty
DATAMODELUTILS_API Response responseFromJson( const Json::Value& json );
// Callback for MR::WebRequest::send
std::function<void( const Json::Value& json )> fromJsonCallback( ResponseCallback onResponse );

} // namespace WebServices
