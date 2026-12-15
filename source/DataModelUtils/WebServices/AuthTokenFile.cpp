#include "AuthTokenFile.h"

#include "../Application.h"

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRSystem.h"

#include <json/value.h>
#include <json/writer.h>

#include <fstream>

namespace
{

std::filesystem::path sTokenDir()
{
    // the folder is named by the application. A console names none to MR::Config and finds the one the application
    // saved by its name, as Application::createAppFolders does; asked before either is named, it is %APPDATA% itself,
    // and a saved token is not found there
    auto dir = MR::getUserConfigDir();
    if ( MR::Config::instance().getAppName().empty() )
    {
        if ( Application::name().empty() )
            Logs::error( "The auth token is looked for before the application is named: the saved one is not found" );
        else
            dir /= MR::asU8String( Application::name() );
    }
    return dir / "Token";
}

} // namespace

namespace WebServices
{

AuthToken loadAuthToken()
{
    const auto json = MR::deserializeJsonValue( sTokenDir() / ".token" );
    if ( !json || !( *json )["token"].isString() )
        return {};

    AuthToken authToken;
    if ( ( *json )["login"].isString() )
        authToken.login = ( *json )["login"].asString();
    authToken.token = ( *json )["token"].asString();
    return authToken;
}

void saveAuthToken( const AuthToken& authToken )
{
    // not encrypted, as earlier builds wrote it
    const auto tokenDir = sTokenDir();
    std::error_code ec;
    if ( !std::filesystem::is_directory( tokenDir, ec ) && !std::filesystem::create_directories( tokenDir, ec ) )
    {
        Logs::error(
            "Cannot create the folder of the auth token {}: {}", PathUtils::pathToString( tokenDir ), ec.message() );
        return;
    }

    Json::Value json;
    json["login"] = authToken.login;
    json["token"] = authToken.token;
    // read by older builds, which drop a token without it
    json["endpoint"] = "";

    std::ofstream ofs( tokenDir / ".token", std::ios_base::binary );
    ofs << json;
}

} // namespace WebServices
