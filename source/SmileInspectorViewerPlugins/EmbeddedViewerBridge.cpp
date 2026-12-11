#include "EmbeddedViewerBridge.h"

#include <json/writer.h>

#ifdef EMSCRIPTEN
#include "emscripten.h"

// clang-format off

EM_JS(void, notify_status_change, (const char* revisionInfoString), {
    try {
        const payload = JSON.parse(UTF8ToString(revisionInfoString));
        console.log("[Notify Setup Status Changed] Payload:", payload);
        const event = new CustomEvent('embedded-viewer:setup-status-changed', { detail: payload });
        window.dispatchEvent(event);
    } catch (error) {
        console.error("[Notify Setup Status Changed] Error:", error);
    }
});

EM_JS(void, notify_event_without_payload, (const char* eventName), {
    try {
        const eventNameString = UTF8ToString(eventName);
        console.log("[Notify Embedded Viewer Event] Event:", eventNameString);
        const event = new CustomEvent(eventNameString);
        window.dispatchEvent(event);
    } catch (error) {
        console.error("[Notify Embedded Viewer Event] Error:", error);
    }
});

EM_JS(void, notify_event_with_payload, (const char* eventName, const char* payloadString), {
    try {
        const eventNameString = UTF8ToString(eventName);
        const payload = JSON.parse(UTF8ToString(payloadString));
        console.log("[Notify Embedded Viewer Event] Event:", eventNameString, "Payload:", payload);
        const event = new CustomEvent(eventNameString, { detail: payload });
        window.dispatchEvent(event);
    } catch (error) {
        console.error("[Notify Embedded Viewer Event] Error:", error);
    }
});

// clang-format on

std::string jsonToString( const Json::Value& json )
{
    Json::StreamWriterBuilder writer;
    writer["indentation"] = "";
    std::string jsonStr = Json::writeString( writer, json );
    return jsonStr;
}

Json::Value jawPairToInfoJson( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Json::Value jsonValue;
    jsonValue["caseId"] = DataModel::Case::instance().getCloudCMSId();
    jsonValue["setupName"] = jawPair->getRevisionName();
    jsonValue["setupUid"] = jawPair->getUid();
    jsonValue["parentSetupUid"] = jawPair->getParentJawPairUid();

    const auto parentJawPair = DataModel::getJawPairByUid( jawPair->getParentJawPairUid() );
    jsonValue["parentSetupName"] = parentJawPair ? parentJawPair->getRevisionName() : "";

    jsonValue["isMainSetup"] = DataModel::Case::instance().getMainJawPairUid() == jawPair->getUid();
    return jsonValue;
};

Json::Value statusChangeToInfoJson(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::RevisionStatus oldStatus,
    const std::string& revisionComment )
{
    Json::Value jsonValue = jawPairToInfoJson( jawPair );
    jsonValue["newStatus"] = MLHelpers::JsonReflection::serializeObject( jawPair->getRevisionStatus() );
    jsonValue["oldStatus"] = MLHelpers::JsonReflection::serializeObject( oldStatus );
    if ( jawPair->getRevisionStatus() == DataModel::RevisionStatus::Rejected )
        jsonValue["revisionComment"] = revisionComment;
    return jsonValue;
}

namespace EmbeddedViewerBridge
{

void notifySetupStatusChanged(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::RevisionStatus oldStatus,
    const std::string& revisionComment )
{
    if ( !jawPair )
        return;

    const auto& revisionInfoJson = statusChangeToInfoJson( jawPair, oldStatus, revisionComment );
    const auto& revisionJsonStr = jsonToString( revisionInfoJson );

    notify_status_change( revisionJsonStr.c_str() );
}

void notifyEditModeEntered()
{
    notify_event_without_payload( "embedded-viewer:edit-mode-entered" );
}

void notifyEditModeExited()
{
    notify_event_without_payload( "embedded-viewer:edit-mode-exited" );
}

void notifyRevisionSaved( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return;

    const auto& revisionInfoJson = jawPairToInfoJson( jawPair );
    const auto& revisionJsonStr = jsonToString( revisionInfoJson );

    notify_event_with_payload( "embedded-viewer:revision-saved", revisionJsonStr.c_str() );
}

} // namespace EmbeddedViewerBridge

#else

namespace EmbeddedViewerBridge
{

void notifySetupStatusChanged(
    const std::shared_ptr<DataModel::JawPair>&, const DataModel::RevisionStatus, const std::string& )
{
    Logs::info( "EmbeddedViewerBridge::notifySetupStatusChanged: not implemented for non-emscripten platforms" );
}

void notifyEditModeEntered()
{
    Logs::info( "EmbeddedViewerBridge::notifyEditModeEntered: not implemented for non-emscripten platforms" );
}

void notifyEditModeExited()
{
    Logs::info( "EmbeddedViewerBridge::notifyEditModeExited: not implemented for non-emscripten platforms" );
}

void notifyRevisionSaved( const std::shared_ptr<DataModel::JawPair>& )
{
    Logs::info( "EmbeddedViewerBridge::notifyRevisionSaved: not implemented for non-emscripten platforms" );
}

} // namespace EmbeddedViewerBridge

#endif // EMSCRIPTEN
