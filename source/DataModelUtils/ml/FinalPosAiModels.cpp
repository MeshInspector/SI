#include "FinalPosAiModels.h"

#include "FinalPosPredictionUtils.h"

#include "DataModelUtils/WebServices/Request.h"
#include "DataModelUtils/WebServices/RequestSending.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include <fmt/format.h>
#include <json/value.h>

namespace
{

int sModelsTimeoutMs()
{
    const int timeoutMs = MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.modelsListTimeoutMs">();
    return timeoutMs > 0 ? timeoutMs : 10000;
}

bool sWorkflowJobs()
{
    return WebServices::getWebJobsParams().finalPosApi == WebServices::FinalPosApiType::workflowJobs;
}

// GET /models of the service FinalPosApi names, without way it is sent
WebServices::Request sModelsRequest( const std::string& accessToken )
{
    const std::string url = sWorkflowJobs() ? WebServices::getEnvironment().webApiUrl + "/final-position/models"
                                            : WebServices::getEnvironment().webConfigurationServiceUrl +
            MLHelpers::getConfig<std::string, "technical.FinalPosPlugin.AIPrediction.modelsPath">();
    WebServices::Request req( url );
    req.setMethod( WebServices::Request::Method::Get );
    req.setHeaders( {
        { "Content-Type", "application/json" },
        { "Authorization", "Bearer " + accessToken },
    } );
    req.setLogName( "AI Final Position /models" );
    return req;
}

} // namespace

namespace FinalPosAiModels
{

Models parseModels( const WebServices::Response& rawResp, const WebServices::FinalPosApiType api )
{
    const auto parseRes = WebServices::parseResponseWithRequiredCode( rawResp, 200 );
    if ( !parseRes )
        return MR::unexpected( parseRes.error() );

    const Json::Value body = FinalPosPredictionUtils::extractWebRequestBody( rawResp );
    const Json::Value& modelsArr = body["models"];
    if ( !modelsArr.isArray() )
        return MR::unexpected( "malformed response: 'models' field is missing or not an array" );

    // workflow-jobs-service names model `id`, as for every job type
    const char* idField = api == WebServices::FinalPosApiType::workflowJobs ? "id" : "model_id";
    std::vector<ModelInfo> models;
    models.reserve( modelsArr.size() );
    for ( const auto& m : modelsArr )
    {
        if ( !m.isObject() || !m[idField].isString() )
            continue;
        ModelInfo info;
        info.modelId = m[idField].asString();
        info.name = m["name"].isString() ? m["name"].asString() : info.modelId;
        info.description = m["description"].isString() ? m["description"].asString() : std::string{};
        info.deprecated = m["deprecated"].isBool() && m["deprecated"].asBool();
        info.isDefault = m["default"].isBool() && m["default"].asBool();
        models.push_back( std::move( info ) );
    }
    Logs::info( "AI Final Position /models: loaded {} model(s).", models.size() );
    return models;
}

// Sent by sendRequestWithoutWaiting with session's token: token that cannot be had comes as failed response
void fetchModels( std::function<void( const Models& models )> onDone )
{
    WebServices::sendRequestWithoutWaiting(
        []( const std::string& accessToken ) -> MR::Expected<WebServices::Request>
        { return sModelsRequest( accessToken ); }, { .timeoutMs = sModelsTimeoutMs() },
        [onDone = std::move( onDone )]( const WebServices::Response& rawResp )
        {
            const auto models = parseModels( rawResp, WebServices::getWebJobsParams().finalPosApi );
            if ( !models )
                Logs::error( "AI Final Position /models: {}", models.error() );
            onDone( models );
        } );
}

void resolveModelByName(
    const std::string& modelName, std::function<void( const std::string& modelId )> onResolved,
    std::function<void( const std::string& error )> onError )
{
    fetchModels(
        [modelName, onResolved = std::move( onResolved ), onError = std::move( onError )]( const Models& models )
        {
            if ( !models )
            {
                if ( onError )
                    onError( fmt::format( "failed to fetch AI Final Position models: {}", models.error() ) );
                return;
            }
            std::string matchedId;
            int matches = 0;
            std::string available;
            for ( const auto& m : *models )
            {
                if ( !available.empty() )
                    available += ", ";
                available += m.name;
                if ( m.name == modelName )
                {
                    ++matches;
                    matchedId = m.modelId;
                }
            }
            if ( matches == 1 )
            {
                if ( onResolved )
                    onResolved( matchedId );
            }
            else if ( matches == 0 )
            {
                if ( onError )
                    onError(
                        fmt::format(
                            "AI Final Position model '{}' not found. Available models: [{}]", modelName,
                            available.empty() ? std::string( "none" ) : available ) );
            }
            else
            {
                if ( onError )
                    onError(
                        fmt::format(
                            "AI Final Position model name '{}' is ambiguous ({} models share it); cannot select by name.",
                            modelName, matches ) );
            }
        } );
}

} // namespace FinalPosAiModels
