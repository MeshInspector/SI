#include "WebSettings.h"

#include "../Application.h"
#include "LCSCommunication.h"
#include "WebAuthorization.h"

#include "Utils/PlatformDepended.h"

#include "MRMesh/MRSerializer.h"

#include <map>
#include <set>

namespace
{
std::string ENV_NAME;

const WebServices::Environment& getEnvironmentByName( const std::string& envName )
{
    if ( envName == "dev" )
        return MLHelpers::getConfig<WebServices::Environment, "technical.WebServices.dev">();
    else if ( envName == "qa" )
        return MLHelpers::getConfig<WebServices::Environment, "technical.WebServices.qa">();
    else if ( envName == "production" )
        return MLHelpers::getConfig<WebServices::Environment, "technical.WebServices.production">();
    static WebServices::Environment def;
    return def;
}

} // namespace

namespace WebServices
{
const Environment& getEnvironment()
{
    if ( ENV_NAME.empty() )
    {
#ifdef EMSCRIPTEN
        ENV_NAME = MLHelpers::getConfig<std::string, "technical.WebServices.EnvironmentWasm">();
#else
        ENV_NAME = MLHelpers::getConfig<std::string, "technical.WebServices.Environment">();
#endif
    }
    return getEnvironmentByName( ENV_NAME );
}

void setEnvironment( const std::string& name )
{
    ENV_NAME = name;
    // switched while running (developer mode): LCS takes presets and choices of user of this environment
    if ( Application::isInitialized() )
        LCS::init();
}

const WebAuthorizationParams& getWebAuthorizationParams()
{
    return getEnvironment().webAuthorizationParams;
}

const WebJobsParams& getWebJobsParams()
{
    return getEnvironment().webJobsParams;
}

bool resetToothChartWithAiSegmentation()
{
    return MLHelpers::getConfig<bool, "technical.WebServices.ResetToothChartWithAiSegmentation">();
}

const std::vector<long>& getRepeatRequaredResponseCodes()
{
    return MLHelpers::getConfig<std::vector<long>, "technical.WebServices.RepeatRequaredResponseCodes">();
}

std::string serializeJson( const Json::Value& json )
{
    Json::StreamWriterBuilder writer;
    writer["indentation"] = "";
    return Json::writeString( writer, json );
}

Json::Value serializeVector3f( const MR::Vector3f& v )
{
    Json::Value out;
    out.append( v.x );
    out.append( v.y );
    out.append( v.z );
    return out;
}

MR::Expected<Json::Value> parseResponse( const Json::Value& response )
{
    const auto code = response["code"].asInt();

    std::string mayBeError;
    if ( response["error"].isString() )
        mayBeError = response["error"].asString();

    if ( ( code < 200 || code > 399 ) && !mayBeError.empty() )
        return MR::unexpected( mayBeError );

    if ( code == 0 )
        return MR::unexpected( "Bad internet connection." );

    std::string text;
    if ( !response["text"].isString() )
    {
        if ( code == 403 )
            return MR::unexpected( "Connection to " + response["url"].asString() + " is forbidden (403)." );
        if ( code == 404 )
            return MR::unexpected( "Not found (404)" );

        return MR::unexpected( mayBeError.empty() ? "Unknown error." : mayBeError );
    }

    text = response["text"].asString();

    auto rootRes = MR::deserializeJsonValue( text );
    if ( !rootRes )
    {
        if ( code == 403 )
            return MR::unexpected( "Connection to " + response["url"].asString() + " is forbidden (403)." );
        if ( code == 404 )
            return MR::unexpected( "Not found (404)" );

        return MR::unexpected( mayBeError.empty() ? "Unknown error." : mayBeError );
    }
    auto& root = *rootRes;

    if ( root.isObject() && root["message"].isString() )
        return MR::unexpected( root["message"].asString() );
    return root;
}

MR::Expected<void> parseResponseWithRequiredCode( const Json::Value& resp, int expectedHttpCode )
{
    return parseResponseWithRequiredCodes( resp, { expectedHttpCode } );
}

MR::Expected<void> parseResponseWithRequiredCodes( const Json::Value& resp, const std::vector<int>& expectedHttpCodes )
{
    const int code = resp["code"].asInt();
    if ( std::find( expectedHttpCodes.begin(), expectedHttpCodes.end(), code ) != expectedHttpCodes.end() )
        return {};

    const auto res = WebServices::parseResponse( resp );
    if ( !res )
        return MR::unexpected( res.error() );

    std::string errMsg = fmt::format( "Received HTTP code {}", resp["code"].asInt() );
    if ( resp["text"].isString() )
    {
        const auto& text = resp["text"].asString();
        if ( !text.empty() )
            errMsg += "\n" + resp["text"].asString();
    }

    return MR::unexpected( errMsg );
}

// parseResponse is deliberately not used on the success path: it turns a "message" field of the body into an
// error, and a payload that carries one is an answer, not a failure.
MR::Expected<Json::Value> parseResponsePayloadWithRequiredCode( const Json::Value& resp, int expectedHttpCode )
{
    if ( const auto res = parseResponseWithRequiredCode( resp, expectedHttpCode ); !res )
        return MR::unexpected( res.error() );

    const auto text = resp["text"].asString();
    auto payload = MR::deserializeJsonValue( text );
    if ( !payload )
        return MR::unexpected( fmt::format( "Could not parse response: {}\n{}", text, payload.error() ) );
    return payload;
}

std::vector<std::string> getWebServicesArgsFromLocalStorage()
{
    // localStorage key -> WebServices config sub-key, with a suffix appended to the stored value.
    struct ConfigOverride
    {
        const char* localStorageKey;
        const char* configSubKey;
        const char* valueSuffix;
    };
    static constexpr ConfigOverride mappings[] = {
        { "api_url", "WebApiUrl", "/v1" },
        { "api_url", "WebPermissionsUrl", "/v1/users/current/permissions" },
        { "api_url", "WebCaseManagementServiceUrl", "/v1/cases" },
        { "api_url", "WebConfigurationServiceUrl", "/" },
        { "api_url", "WebLogger.url", "/v1/logs" },
        { "api_url", "WebLogger.urlMetric", "/v1/metrics" },
    };
    // The active environment is picked later from config (EnvironmentWasm), which isn't loaded yet at
    // startup, so override all of them with the same localStorage-provided values.
    static constexpr const char* environments[] = { "dev", "qa", "production" };

    // Read each distinct localStorage key once (api_url is referenced by several sub-keys).
    std::set<std::string> keys;
    for ( const auto& mapping : mappings )
        keys.insert( mapping.localStorageKey );
    std::map<std::string, std::string> values;
    for ( const auto& key : keys )
        values.emplace( key, Utils::Platform::getLocalStorageItem( key.c_str() ) );

    std::vector<std::string> args;
    for ( const char* env : environments )
    {
        for ( const auto& mapping : mappings )
        {
            const std::string& value = values.at( mapping.localStorageKey );
            if ( value.empty() )
                continue;
            args.push_back( std::string( "-config.technical.WebServices." ) + env + "." + mapping.configSubKey );
            args.push_back( value + mapping.valueSuffix );
        }
    }
    return args;
}

} // namespace WebServices
