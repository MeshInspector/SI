#include "Application.h"

#include "ConfigServiceSync.h"
#include "LibrariesManager.h"
#include "MainThread.h"
#include "TaskManager.h"
#include "WebServices/LCSCommunication.h"
#include "WebServices/WebAuthorization.h"
#include "WebServices/WebLogService.h"

#include "Utils/FatalErrors.h"
#include "Utils/Logs.h"
#include "Utils/SystemUtils.h"
#include "Utils/TaskLoopTimer.h"
#include "Utils/WebLogger.h"

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRStringConvert.h"
#include "MRMesh/MRSystem.h"

#include <atomic>
#include <optional>

#ifdef EMSCRIPTEN
#include <emscripten.h>

// The page waits for this event before it talks to the application
EM_JS( void, notify_initialized, ( const char* appName ), {
    try
    {
        const name = UTF8ToString( Number( appName ) );
        console.log( "[Notify Wasm <" + name + "> Initialization]" );
        const event = new CustomEvent( 'smileinspector:app-ready' );
        window.dispatchEvent( event );
    }
    catch ( error )
    {
        console.error( "[Notify Wasm <" + name + "> Initialization] Error:", error );
    }
} );
#endif

namespace
{

Utils::CaseType applicationTypeValue = Utils::CaseType::Orthodontical;

std::string appName;
std::string appVersion;
bool developerMode = false;
std::atomic_bool initialized = false;

std::filesystem::path pathFolderApp;
std::filesystem::path pathFolderData;
std::filesystem::path pathFolderAutosave;
std::filesystem::path pathFolderLibrariesTeeth;
std::filesystem::path pathFolderLibrariesAttachments;
std::filesystem::path pathFolderLibrariesFixtureBase;
std::filesystem::path pathFolderConfiguration;

// Wait of whenInitialized, one per process: application or console waits for itself once
struct InitializedWait
{
    std::optional<Threading::MainThread> mainThread;
    std::function<void()> onReady; // empty: no wait
    std::function<bool()> onWaiting;
    std::function<bool()> extraReady;
    // check posted and not run yet: stalled loop gets no second one
    std::atomic<bool> posted = false;
    // Last: stopped before members its callback reaches go
    Utils::Platform::TaskLoopTimer timer;
};

std::filesystem::path sCreateTempFolderIfNeeded(
    const std::filesystem::path& parentFolder, const std::string& folderName )
{
    std::error_code ec;
    const auto backup = folderName.empty() ? parentFolder : parentFolder / folderName;

    if ( std::filesystem::exists( backup, ec ) )
        return backup;

    if ( !create_directories( backup, ec ) )
    {
        Logs::error(
            "Cannot create temporary directory {} : {}", MR::utf8string( backup ), MR::systemToUtf8( ec.message() ) );
        return {};
    }
    Logs::info( "Temporary directory {} created successfully", MR::utf8string( backup ) );

    return backup;
}

std::filesystem::path sCreateTempAppFolderIfNeeded( const std::string& appFolderName )
{
    std::error_code ec;
    const auto tmp = std::filesystem::temp_directory_path( ec );
    if ( ec )
    {
        Logs::error( "Cannot get temporary directory : {}", MR::systemToUtf8( ec.message() ) );
        return {};
    }

    return sCreateTempFolderIfNeeded( tmp / appFolderName, "" );
}

InitializedWait& sInitializedWait()
{
    static InitializedWait wait;
    return wait;
}

void sEndInitializedWait()
{
    auto& wait = sInitializedWait();
    wait.timer.stop();
    wait.onReady = {};
    wait.onWaiting = {};
    wait.extraReady = {};
}

// On main thread, posted by timer of wait
void sCheckInitialized()
{
    auto& wait = sInitializedWait();
    wait.posted = false;
    if ( !wait.onReady )
        return; // ended meanwhile
    if ( !Application::isInitialized() || ( wait.extraReady && !wait.extraReady() ) )
    {
        if ( wait.onWaiting && !wait.onWaiting() )
            sEndInitializedWait();
        return;
    }
    const auto onReady = std::move( wait.onReady );
    sEndInitializedWait();
    onReady();
}

} // namespace

namespace Application
{

void setName( const std::string& value )
{
    appName = value;
    Logs::WebLogger::setService( name(), version() );
}

void setVersion( const std::string& value )
{
    appVersion = value;
    Logs::WebLogger::setService( name(), version() );
}

const std::string& name()
{
    return appName;
}

const std::string& version()
{
    return appVersion;
}

std::string productInfo()
{
    return fmt::format( "{}_{} ({}-bit)", name(), version(), Utils::System::getSystemBitness() );
}

Utils::CaseType type()
{
    return applicationTypeValue;
}

void setType( const Utils::CaseType appType )
{
    applicationTypeValue = appType;
}

bool isDeveloperMode()
{
    return developerMode;
}

void setDeveloperMode( const bool enabled )
{
    developerMode = enabled;
}

void markInitialized()
{
    if ( initialized )
        return; // a milestone: reported once

#ifdef EMSCRIPTEN
    notify_initialized( name().c_str() );
#endif
    initialized = true;
    Logs::info( "Application initialized" );
    // account's configuration is applied by now: LCS starts from its defaults and user's choices
    WebServices::LCS::init();
    DataModel::signal()( { Event::Type::AppInitialized } );
}

bool isInitialized()
{
    return initialized;
}

void startServices( const Threading::MainThread& mainThread, const StartHooks& hooks )
{
    // before the sign-in, after which the configuration is fetched: what is fetched comes back to the main thread
    TaskManager::instance().setMainThread( mainThread );
    Libraries::setMainThread( mainThread );
    ConfigServiceSync::instance().setMainThread( mainThread );
    if ( hooks.beforeSync )
        hooks.beforeSync();
    // the account's configuration is fetched on the token: listened for before any token can come, a handed over one
    // included
    ConfigServiceSync::instance().start();
    if ( hooks.beforeSignIn )
        hooks.beforeSignIn();
    // listens before the sign-in starts: the token it waits for comes from it
    WebServices::WebLogService::instance().setMainThread( mainThread );
    auto& auth = WebServices::WebAuthorization::instance();
    auth.setMainThread( mainThread );
    // with a session handed over before the start, the saved token is not tried at all
    auth.startAuthorization();
}

void whenInitialized(
    const Threading::MainThread& mainThread, std::function<void()> onReady, std::function<bool()> onWaiting,
    std::function<bool()> extraReady )
{
    auto& wait = sInitializedWait();
    if ( wait.onReady )
        MLHelpers::fatalError( "whenInitialized: application is waited for already" );
    wait.mainThread = mainThread;
    wait.onReady = std::move( onReady );
    wait.onWaiting = std::move( onWaiting );
    wait.extraReady = std::move( extraReady );
    // timer only posts check: loop is not turned for it, no window is waited for, its frame is not user's activity
    constexpr int cCheckPeriodMs = 1000;
    wait.timer.start(
        [&wait]()
        {
            if ( !wait.posted.exchange( true ) )
                wait.mainThread->postOwn( sCheckInitialized );
            return true;
        },
        cCheckPeriodMs );
}

void createAppFolders()
{
    pathFolderApp = sCreateTempAppFolderIfNeeded( name() );

    // A subfolder, so that wasm mounts it alone and the config files beside it stay as they are. The
    // console names no application to MR::Config, and would land right in the user's config root
    auto userFolder = MR::getUserConfigDir();
    if ( MR::Config::instance().getAppName().empty() )
        userFolder /= MR::asU8String( name() );
    pathFolderData = sCreateTempFolderIfNeeded( userFolder, "Data" );
    // Beside Data, not in it: wasm writes the mounted Data back whole, and a tab would delete the copies of the
    // cases other tabs saved after it had read it
    pathFolderAutosave = sCreateTempFolderIfNeeded( userFolder, "Autosave" );
    if ( !pathFolderData.empty() )
    {
        pathFolderLibrariesTeeth = sCreateTempFolderIfNeeded( pathFolderData, "LibrariesTeeth" );
        pathFolderLibrariesAttachments = sCreateTempFolderIfNeeded( pathFolderData, "LibrariesAttachments" );
        pathFolderLibrariesFixtureBase = sCreateTempFolderIfNeeded( pathFolderData, "LibrariesFixtureBase" );
        pathFolderConfiguration = sCreateTempFolderIfNeeded( pathFolderData, "Configuration" );
    }
}

std::filesystem::path& tempFolder()
{
    return pathFolderApp;
}

std::filesystem::path& dataFolder()
{
    return pathFolderData;
}

std::filesystem::path& folderAutosave()
{
    return pathFolderAutosave;
}

std::filesystem::path& folderLibrariesTeeth()
{
    return pathFolderLibrariesTeeth;
}

std::filesystem::path& folderLibrariesAttachments()
{
    return pathFolderLibrariesAttachments;
}

std::filesystem::path& folderLibrariesFixtureBase()
{
    return pathFolderLibrariesFixtureBase;
}

std::filesystem::path& folderConfiguration()
{
    return pathFolderConfiguration;
}

} // namespace Application
