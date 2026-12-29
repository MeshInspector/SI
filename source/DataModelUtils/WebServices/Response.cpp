#include "Response.h"

#include <json/value.h>

#include <utility>

namespace
{

std::string sStringField( const Json::Value& json, const char* const name )
{
    return json[name].isString() ? json[name].asString() : std::string();
}

} // namespace

namespace WebServices
{

std::string Response::toString() const
{
    Json::Value json;
    json["url"] = url;
    json["code"] = code;
    json["text"] = text;
    json["error"] = error;
    if ( requestStillRunning )
        json["requestStillRunning"] = true;
    return json.toStyledString();
}

Response responseFromJson( const Json::Value& json )
{
    if ( !json.isObject() )
        return {};
    return {
        .url = sStringField( json, "url" ),
        .code = json["code"].isInt() ? json["code"].asInt() : 0,
        .text = sStringField( json, "text" ),
        .error = sStringField( json, "error" ) };
}

std::function<void( const Json::Value& json )> fromJsonCallback( ResponseCallback onResponse )
{
    return [onResponse = std::move( onResponse )]( const Json::Value& json )
    {
        if ( onResponse )
            onResponse( responseFromJson( json ) );
    };
}

} // namespace WebServices
