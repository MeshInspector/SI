#include "FinalPosAiModelsService.h"

#include "FinalPosPredictionUtils.h"

#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/WebRequestFuture.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "MRViewer/MRWebRequest.h"

#include <fmt/format.h>
#include <json/value.h>

namespace
{

using Models = MR::Expected<std::vector<FinalPosAiModelsService::ModelInfo>>;

int sModelsTimeoutMs()
{
    const int timeoutMs = MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.modelsListTimeoutMs">();
    return timeoutMs > 0 ? timeoutMs : 10000;
}

// GET /models of the configuration service, without the way it is sent
MR::WebRequest sModelsRequest( const std::string& accessToken )
{
    const std::string modelsPath =
        MLHelpers::getConfig<std::string, "technical.FinalPosPlugin.AIPrediction.modelsPath">();
    MR::WebRequest req( WebServices::getEnvironment().webConfigurationServiceUrl + modelsPath );
    req.setMethod( MR::WebRequest::Method::Get );
    req.setHeaders( {
        { "Content-Type", "application/json" },
        { "Authorization", "Bearer " + accessToken },
    } );
    req.setLogName( "AI Final Position /models" );
    return req;
}

// The models in the answer of the service; the error in English, for the log and as the detail the user is shown
Models sParseModels( const Json::Value& rawResp )
{
    const auto parseRes = WebServices::parseResponseWithRequiredCode( rawResp, 200 );
    if ( !parseRes )
        return MR::unexpected( parseRes.error() );

    const Json::Value body = FinalPosPredictionUtils::extractWebRequestBody( rawResp );
    const Json::Value& modelsArr = body["models"];
    if ( !modelsArr.isArray() )
        return MR::unexpected( "malformed response: 'models' field is missing or not an array" );

    std::vector<FinalPosAiModelsService::ModelInfo> models;
    models.reserve( modelsArr.size() );
    for ( const auto& m : modelsArr )
    {
        if ( !m.isObject() || !m["model_id"].isString() )
            continue;
        FinalPosAiModelsService::ModelInfo info;
        info.modelId = m["model_id"].asString();
        info.name = m["name"].isString() ? m["name"].asString() : info.modelId;
        info.description = m["description"].isString() ? m["description"].asString() : std::string{};
        info.deprecated = m["deprecated"].isBool() && m["deprecated"].asBool();
        info.isDefault = m["default"].isBool() && m["default"].asBool();
        models.push_back( std::move( info ) );
    }
    Logs::info( "AI Final Position /models: loaded {} model(s).", models.size() );
    return models;
}

// The models, handed to @p onDone on the main thread; the request goes by sendRequestWithoutWaiting with the session's
// token, which is renewed without waiting in wasm and on the worker of the request on the desktop. An error is logged
// here - a token that cannot be had comes as the failed response
void sFetchModels( std::function<void( const Models& models )> onDone )
{
    WebServices::sendRequestWithoutWaiting(
        []( const std::string& accessToken ) -> MR::Expected<MR::WebRequest> { return sModelsRequest( accessToken ); },
        { .timeoutMs = sModelsTimeoutMs() },
        [onDone = std::move( onDone )]( const Json::Value& rawResp )
        {
            const auto models = sParseModels( rawResp );
            if ( !models )
                Logs::error( "AI Final Position /models: {}", models.error() );
            onDone( models );
        } );
}

} // namespace

void FinalPosAiModelsService::drawSelector( float width )
{
    std::string preview = s_tr( "Default" );
    if ( !selectedModelId_.empty() )
    {
        preview = selectedModelId_;
        for ( const auto& m : models_ )
        {
            if ( m.modelId == selectedModelId_ )
            {
                preview = m.name;
                break;
            }
        }
    }

    ImGui::SetNextItemWidth( width );
    SI::UI::comboAsyncLoad(
        "##FinalPosAiModel", preview, load_, [this] { fetchAvailableModels_(); },
        [this]
        {
            const bool defaultSelected = selectedModelId_.empty();
            if ( ImGui::Selectable( s_tr( "Default" ).c_str(), defaultSelected ) )
                selectedModelId_.clear();
            if ( defaultSelected )
                ImGui::SetItemDefaultFocus();

            for ( const auto& m : models_ )
            {
                std::string label = m.name;
                if ( m.isDefault )
                    label += s_tr( " (default)" );
                if ( m.deprecated )
                    label += s_tr( " [deprecated]" );
                const bool selected = ( selectedModelId_ == m.modelId );
                if ( ImGui::Selectable( ( label + "##" + m.modelId ).c_str(), selected ) )
                    selectedModelId_ = m.modelId;
                if ( !m.description.empty() )
                    ImGuiHelpers::setTooltipIfHovered( m.description.c_str() );
                if ( selected )
                    ImGui::SetItemDefaultFocus();
            }
        } );
}

void FinalPosAiModelsService::fetchModels(
    std::function<void( const std::vector<ModelInfo>& )> onDone,
    std::function<void( const std::string& )> onError ) const
{
    sFetchModels(
        [onDone = std::move( onDone ), onError = std::move( onError )]( const Models& models )
        {
            if ( !models )
            {
                if ( onError )
                    onError( models.error() );
                return;
            }
            if ( onDone )
                onDone( *models );
        } );
}

void FinalPosAiModelsService::fetchAvailableModels_()
{
    if ( load_.state == SI::UI::AsyncLoadState::Loading )
        return;
    load_.state = SI::UI::AsyncLoadState::Loading;
    load_.error.clear();

    sFetchModels(
        [this]( const Models& models )
        {
            load_.state = SI::UI::AsyncLoadState::Loaded;
            models_.clear();
            // the wrapper is translated, the detail - the service's own words - stays English
            if ( !models )
            {
                load_.error = fmt::format( f_tr( "Failed to load models: {}" ), models.error() );
                return;
            }
            models_ = *models;
        } );
}
