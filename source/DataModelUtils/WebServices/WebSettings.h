#pragma once

#include "../exports.h"

namespace WebServices
{

// How far a server job has come, 0..1, and what it is doing - an untranslated msgid, which whoever shows it
// passes through s_tr. Returning false stops the job.
using JobProgressCallback = std::function<bool( float progress, const std::string& stage )>;

struct WebAuthorizationParams
{
    bool UseWebAuthorizationInDesktop = false;
    bool UseWebAuthorizationInWasm = false;
    bool AllowSignUp = true;
    bool AllowPasswordRecovery = true;
    std::string DeepLinkUrl;
    bool UseBrowserAuthorization = true;
    // where desktop opens pages of sign-in, sign-up and password recovery in system browser
    std::string BrowserAuthorizationUrl;
    std::string OidcDesktopSignInPath = "sign-in";
    MLHELPERS_REFLECTED((UseWebAuthorizationInDesktop)(UseWebAuthorizationInWasm)(AllowSignUp)(AllowPasswordRecovery)(DeepLinkUrl)(UseBrowserAuthorization)(BrowserAuthorizationUrl)(OidcDesktopSignInPath))
};

enum class SegmentationApiType
{
    jobs,
    workflowJobs
};

enum class ArticulationApiType
{
    jobs,
    workflowJobs
};

enum class FinalPosApiType
{
    jobs,
    workflowJobs
};

struct WebJobsParams
{
    std::string url;
    int timeout;
    SegmentationApiType segmentationApi = SegmentationApiType::jobs;
    ArticulationApiType articulationApi = ArticulationApiType::jobs;
    FinalPosApiType finalPosApi = FinalPosApiType::workflowJobs;
    MLHELPERS_REFLECTED(("Url", url) ("HttpSessionTimeout", timeout) ("SegmentationApi", segmentationApi) ("ArticulationApi", articulationApi) ("FinalPosApi", finalPosApi))
};

struct WebLogServiceSettings
{
    std::string logLevel;
    std::string url;
    std::string urlMetric;
    int batchSize = 20;
    int sendInterval = 10;
    bool enabled = false;
    MLHELPERS_REFLECTED( (logLevel) (url) (urlMetric) (batchSize) (sendInterval) (enabled) )
};

// Local Cache Service the application may talk to, as offered in Settings
struct LCSPreset
{
    std::string name;
    std::string host;
    int port = 0;
    MLHELPERS_REFLECTED( ( "Name", name )( "Host", host )( "Port", port ) )
};

struct Environment
{
    std::string name;
    std::string webAppUrl;
    std::string webViewerUrl;
    std::string webPatientViewerUrl; // DEPRECATED: not read, kept so that configs still carrying it are read
    std::string webApiUrl;
    std::string webPermissionsUrl;
    std::string webCaseManagementServiceUrl;
    std::string webCaseManagementServicePortalUrl;
    std::string webBillingPortalUrl; // opened by BillingWidget's "Manage Account" button
    bool webLCSEnabled = false; // LCS used unless user turns it off in Settings
    std::vector<LCSPreset> webLCSPresets; // empty: no LCS
    // DEPRECATED: not read, kept so configs that still set them load; use webLCSPresets
    std::string webLCSHost;
    int webLCSPort = 0;
    WebAuthorizationParams webAuthorizationParams;
    WebJobsParams webJobsParams;
    bool webConfigurationServiceEnabled;
    std::string webConfigurationServiceUrl;
    WebLogServiceSettings webLogParams;
    MLHELPERS_REFLECTED((name)("WebAppUrl", webAppUrl)("WebViewerUrl", webViewerUrl)("WebPatientViewerUrl", webPatientViewerUrl)("WebAuthorizationParams", webAuthorizationParams)("WebJobsParams", webJobsParams)("WebApiUrl", webApiUrl)("WebPermissionsUrl", webPermissionsUrl)("WebCaseManagementServiceUrl", webCaseManagementServiceUrl)("WebCaseManagementServicePortalUrl", webCaseManagementServicePortalUrl)("WebBillingPortalUrl", webBillingPortalUrl)("WebLCSEnabled", webLCSEnabled)("WebLCSPresets", webLCSPresets)("WebLCSHost", webLCSHost)("WebLCSPort", webLCSPort)("WebConfigurationServiceEnabled", webConfigurationServiceEnabled)("WebConfigurationServiceUrl", webConfigurationServiceUrl)("WebLogger", webLogParams))
};

DATAMODELUTILS_API const Environment& getEnvironment();
DATAMODELUTILS_API void setEnvironment( const std::string& name );

DATAMODELUTILS_API std::vector<std::string> getWebServicesArgsFromLocalStorage();

DATAMODELUTILS_API const WebAuthorizationParams& getWebAuthorizationParams();

DATAMODELUTILS_API const WebJobsParams& getWebJobsParams();
DATAMODELUTILS_API bool resetToothChartWithAiSegmentation();
DATAMODELUTILS_API const std::vector<long>& getRepeatRequaredResponseCodes();
DATAMODELUTILS_API std::string serializeJson( const Json::Value& json );
DATAMODELUTILS_API Json::Value serializeVector3f( const MR::Vector3f& v );
DATAMODELUTILS_API MR::Expected<Json::Value> parseResponse( const Json::Value& response );
DATAMODELUTILS_API MR::Expected<void> parseResponseWithRequiredCode(
    const Json::Value& resp, int expectedHttpCode = 200 );
DATAMODELUTILS_API MR::Expected<void> parseResponseWithRequiredCodes(
    const Json::Value& resp, const std::vector<int>& expectedHttpCodes );
// The payload of a response with the expected code: its "text" parsed as json. The code is checked the way
// parseResponseWithRequiredCode checks it, so a caller that needs the answer asks once.
DATAMODELUTILS_API MR::Expected<Json::Value> parseResponsePayloadWithRequiredCode(
    const Json::Value& resp, int expectedHttpCode = 200 );

} // namespace WebServices
