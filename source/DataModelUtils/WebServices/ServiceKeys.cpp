#include "ServiceKeys.h"

#include "ConfigurationService.h"
#include "WebApi.h"
#include "WebSettings.h"

#include "MRMesh/MRSerializer.h"

namespace
{

constexpr char cServiceKeysPath[] = "v1/configurations/smileinspector-keys";

std::optional<std::string> sNonEmptyString( const Json::Value& keys, const char* name )
{
    const auto& value = keys[name];
    if ( !value.isString() || value.asString().empty() )
        return {};
    return value.asString();
}

} // namespace

namespace WebServices
{

MR::Expected<ServiceKeys> requestServiceKeys()
{
    if ( !isWebConfigurationServiceEnabled() )
        return MR::unexpected( std::string( "the configuration service, the only source of the keys, is disabled" ) );

    auto request = makeAuthorizedRequest(
        getEnvironment().webConfigurationServiceUrl + cServiceKeysPath, RequestSync::cDefaultTimeoutMs );
    if ( !request )
        return MR::unexpected( fmt::format( "the configuration service was not asked for keys: {}", request.error() ) );
    const Json::Value response = request->get();
    const int code = response["code"].asInt();
    if ( code != 200 )
    {
        const std::string transportError = response["error"].isString() ? response["error"].asString() : "";
        return MR::unexpected(
            fmt::format(
                "the configuration service gave no keys: HTTP {}{}", code,
                transportError.empty() ? "" : ", " + transportError ) );
    }

    // the error of the parser is dropped too: it may quote the text it failed on
    const auto keys = MR::deserializeJsonValue( response["text"].asString() );
    if ( !keys || !keys->isObject() )
        return MR::unexpected( std::string( "the configuration service answered with no object of keys" ) );

    ServiceKeys serviceKeys;
    const auto jiraUser = sNonEmptyString( *keys, "jira_api_user" );
    const auto jiraApiKey = sNonEmptyString( *keys, "jira_api_key" );
    if ( jiraUser && jiraApiKey )
        serviceKeys.jira = JiraAccount{ .user = *jiraUser, .apiKey = *jiraApiKey };
    else if ( jiraUser || jiraApiKey )
        Logs::warn( "The configuration service gave half of the Jira account; it is not used" );
    serviceKeys.dentalMeshApiKey = sNonEmptyString( *keys, "dentalmesh_api_key" );

    Logs::info(
        "Keys of services received: Jira account {}, DentalMesh key {}", serviceKeys.jira ? "yes" : "no",
        serviceKeys.dentalMeshApiKey ? "yes" : "no" );
    return serviceKeys;
}

} // namespace WebServices
