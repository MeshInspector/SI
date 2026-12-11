#include "RemoteUtils.h"

namespace RemoteUtils
{

Json::Value errorJson( const char* message, const int status )
{
    Json::Value node;
    node["status"] = status;
    node["message"] = message ? message : "Plugin was not found";
    if ( message )
        Logs::error( "{}", message );

    return node;
}

Json::Value errorJson( const std::string& message, const int status )
{
    return errorJson( message.c_str(), status );
}

Json::Value okJson()
{
    Json::Value node;
    node["status"] = 200;
    node["message"] = "OK";

    return node;
}

} // namespace RemoteUtils
