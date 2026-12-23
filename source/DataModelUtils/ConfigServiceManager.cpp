#include "ConfigServiceManager.h"

#include "Application.h"
#include "LibrariesAttachmentsManager.h"
#include "LibrariesFixtureBaseManager.h"
#include "LibrariesManager.h"
#include "LibrariesTeethManager.h"
#include "MainThread.h"
#include "TaskDownload.h"
#include "TaskManager.h"
#include "WebServices/ConfigurationService.h"
#include "WebServices/WebAuthorization.h"

#include "MRMesh/MRSerializer.h"

#include <atomic>

namespace
{

// Every kind of file the manifest may name for us, each fetched by its own manager
std::vector<Libraries::LibrariesManager*> sLibrariesManagers()
{
    return {
        &Libraries::LibrariesTeeth::instance(), &Libraries::LibrariesAttachments::instance(),
        &Libraries::LibrariesFixtureBase::instance() };
}

// Manifest queued and not read by managers yet: with task state of TaskManager tells whether one is on its way. Left
// set by failed fetch - task state then says Failed, and restart of task makes it count again
std::atomic<bool> sManifestUnread = false;

bool sIsTaskUnderWay( const std::string& taskName, const bool unread )
{
    const auto state = TaskManager::instance().getTaskState( taskName );
    if ( !state )
        return false;
    // Finished before onFinished is called: unread covers it till result is taken
    return *state == TaskManager::TaskState::Pending || *state == TaskManager::TaskState::Running ||
        ( *state == TaskManager::TaskState::Finished && unread );
}

} // namespace

namespace ConfigServiceManager
{

void loadDataFromServer()
{
    // The manifest is worth fetching only for a kind the configuration lets be fetched
    const auto managers = sLibrariesManagers();
    if ( std::ranges::none_of( managers, []( const auto* manager ) { return manager->loadsFromServer(); } ) )
    {
        Logs::info( "Libraries download is disabled by config" );
        return;
    }
    const bool manifestFromService = MLHelpers::getConfig<bool, "technical.Manifest.LoadFromConfigurationService">();
    const bool serviceEnabled = WebServices::isWebConfigurationServiceEnabled();
    if ( !manifestFromService || !serviceEnabled )
    {
        Logs::info(
            "Libraries are not downloaded: only the configuration service gives their manifest, and "
            "Manifest.LoadFromConfigurationService is {}, the service is {}",
            manifestFromService ? "on" : "off", serviceEnabled ? "enabled" : "disabled" );
        return;
    }

    const std::string name = WebServices::ConfigService::getManifestFileName();

    std::shared_ptr<TaskDownload> task = std::make_shared<TaskDownload>();
    task->name = Libraries::LibrariesManager::downloadTaskName( name );

    TaskDownload::DownloadData data;
    data.name = name;
    data.type = TaskDownload::FileForDownloadType::Config;
    data.authToken = WebServices::WebAuthorization::instance().getAccessToken();
    // kept by its checksum beside the other files of the service: an unchanged manifest is not fetched again
    data.cacheFolder = Application::folderConfiguration();
    task->setData( std::move( data ) );

    task->onFinished = [name]( std::shared_ptr<TaskManager::ITaskResult> result )
    {
        const auto resDownload = std::dynamic_pointer_cast<TaskDownload::DownloadResult>( result );
        if ( !resDownload )
        {
            sManifestUnread = false;
            return;
        }
        // an empty path is the Config Service saying it has no manifest for this account
        if ( resDownload->filePath.empty() )
        {
            Logs::info( "Manifest file '{}' is not provided by the server", name );
            sManifestUnread = false;
            return;
        }
        Logs::info( "Manifest file '{}' downloaded successfully!", name );
        const auto resParse = MR::deserializeJsonValue( resDownload->filePath );
        if ( !resParse )
        {
            Logs::error( "Can't parse manifest file '{}': {}", name, resParse.error() );
            sManifestUnread = false;
            return;
        }
        Threading::MainThread::post(
            [manifestJson = resParse.value()]
            {
                for ( auto* manager : sLibrariesManagers() )
                {
                    if ( manager->loadsFromServer() )
                        manager->initDataFromServer( manifestJson );
                }
                sManifestUnread = false;
            } );
    };
    task->onError = [name]( const std::string& error )
    {
        Logs::error( "Can't load manifest file '{}' from server: {}", name, error );
    };

    sManifestUnread = true;
    TaskManager::instance().addTask( std::move( task ) );
}

bool isManifestPending()
{
    return sIsTaskUnderWay(
        Libraries::LibrariesManager::downloadTaskName( WebServices::ConfigService::getManifestFileName() ),
        sManifestUnread );
}

} // namespace ConfigServiceManager
