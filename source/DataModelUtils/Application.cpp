#include "Application.h"

#include "WebServices/LCSCommunication.h"

#include "Utils/Logs.h"
#include "Utils/SystemUtils.h"
#include "Utils/WebLogger.h"

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRStringConvert.h"
#include "MRMesh/MRSystem.h"

#include <atomic>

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
