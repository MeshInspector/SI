#include "SubmitBug.h"

#ifdef _WIN32

#include "DataModelUtils/WebServices/ServiceKeys.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "Utils/FileIO.h"

#include "MRMesh/MRChrono.h"
#include "MRMesh/MRConfig.h"
#include "MRMesh/MRImageSave.h"
#include "MRMesh/MRLog.h"
#include "MRMesh/MRObjectSave.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSystem.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRMesh/MRZip.h"
#include "MRViewer/MRGetSystemInfoJson.h"
#include "MRViewer/MRProgressBar.h"

namespace
{
std::filesystem::path takeScreenshot( std::filesystem::path uniqueFolder )
{
    auto resolution = MR::getViewerInstance().framebufferSize;

    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t( now );
    auto name = fmt::format( "Screenshot_{:%Y-%m-%d_%H-%M-%S}", MR::LocaltimeOrZero( t ) );

    auto savePath = uniqueFolder;
    savePath /= name;
    savePath += ".png";
    std::vector<MR::Color> backgroundBackup;

    bool transparentBg = true;
    if ( transparentBg )
    {
        for ( auto& vp : MR::getViewerInstance().viewport_list )
        {
            auto params = vp.getParameters();
            backgroundBackup.push_back( params.backgroundColor );
            params.backgroundColor = MR::Color( 0, 0, 0, 0 );
            vp.setParameters( params );
        }
    }
    auto image = MR::getViewerInstance().captureSceneScreenShot( resolution );
    if ( transparentBg )
    {
        int i = 0;
        for ( auto& vp : MR::getViewerInstance().viewport_list )
        {
            auto params = vp.getParameters();
            params.backgroundColor = backgroundBackup[i];
            i++;
            vp.setParameters( params );
        }
    }
    auto res = MR::ImageSave::toAnySupportedFormat( image, savePath );
    if ( !res.has_value() )
    {
        Logs::error( "Error saving screenshot: {}", res.error() );
        return {};
    }
    return savePath;
}

} // namespace

MR::Expected<SubmitJiraBug::JiraIssueResult> submitBug( const JiraBugProject& project, const BugReport& report )
{
    const auto serviceKeys = WebServices::requestServiceKeys();
    if ( !serviceKeys )
        return MR::unexpected( "Cannot get the Jira account: " + serviceKeys.error() );
    if ( !serviceKeys->jira )
        return MR::unexpected( std::string( "Cannot get the Jira account: the configuration service gave none" ) );

    std::vector<std::string> files;

    Json::Value sysJson = MR::GetSystemInfoJson();
    MR::UniqueTemporaryFolder submitBugData;
    if ( !submitBugData )
        return MR::unexpected( "Cannot create temporary folder" );
    std::filesystem::path systemInfoFilePath = submitBugData;
    systemInfoFilePath /= "systemInfo.json";
    if ( Utils::FileIO::saveUTF8JsonToFile( sysJson, systemInfoFilePath ) )
        files.push_back( systemInfoFilePath.string() );

    auto screenshotFilePath = takeScreenshot( submitBugData );
    if ( std::filesystem::exists( screenshotFilePath ) )
        files.push_back( screenshotFilePath.string() );

    auto configFilePath = MR::getUserConfigFilePath();
    if ( std::filesystem::exists( configFilePath ) )
        files.push_back( MR::utf8string( configFilePath ) );

    auto logFile = MR::Logger::instance().getLogFileName();
    if ( std::filesystem::exists( logFile ) )
        files.push_back( MR::utf8string( logFile ) );

    if ( report.attachCaseDataToBug )
    {
        if ( report.saveCaseForAttachment )
        {
            std::filesystem::path saveFile = submitBugData;
            saveFile /= "case.zip";
            {
                if ( const auto res =
                         DataModel::Case::instance().save( saveFile, MR::ProgressBar::callBackSetProgress ) )
                {
                    files.push_back( MR::utf8string( saveFile ) );
                }
            }
        }
        else
        {
            if ( !report.autosaveCopy.empty() )
            {
                std::filesystem::path zipFile = submitBugData;
                zipFile /= "autosave.zip";
                if ( auto zipped = MR::compressZip( zipFile, report.autosaveCopy ) )
                {
                    files.push_back( MR::utf8string( zipFile ) );
                }
            }
        }
    }

    SubmitJiraBug::JiraIssueResult issue;
    SubmitJiraBug::JiraSubmitBugParams params;
    params.files = files;
    params.summary = report.summary.empty() ? "Test bug" : report.summary;
    params.description = report.description.empty() ? "Test submit bug functionality dummy bug." : report.description;
    params.description += "\nVersion " + report.productInfo;

    if ( auto jsonValue = MR::Config::instance().getJsonValue( "codeBase" ) )
    {
        if ( jsonValue.isString() )
        {
            std::string codeBase = jsonValue.asString();
            params.description += "\nCode base: " + codeBase;
        }
    }

    auto cmsId = DataModel::Case::instance().getCloudCMSId();
    if ( !cmsId.empty() )
    {
        params.description += ( "\nCase Id: " + cmsId );
    }
    auto caseName = DataModel::Case::instance().getCaseName();
    if ( !caseName.empty() )
    {
        params.description += ( "\nCase Name: " + caseName );
    }
    const auto& authorization = WebServices::WebAuthorization::instance();
    params.description += "\nUser login (e-mail): " + authorization.signedInEmail() + "\n";
    params.description += "Account: " + authorization.accountName();

    auto webEnv = WebServices::getEnvironment();
    const auto& url = webEnv.webCaseManagementServiceUrl;
    const auto& environmentName = webEnv.name;

    params.description += ( "\nWebServices:CaseManagementServiceUrl: " + url );
    params.description += ( "\nWebServices:Environment: " + environmentName );

    params.projectKey = project.projectKey;
    params.jiraBaseUrl = project.jiraBaseUrl;
    params.priority = "Medium";
    params.username = serviceKeys->jira->user;
    params.password = serviceKeys->jira->apiKey;

    issue = SubmitJiraBug::toJira( params );
    if ( issue.error.empty() )
        return issue;
    else
        return MR::unexpected( issue.error );
}

#endif // _WIN32
