#include "SmileInspectorViewerInit.h"

#include "SmileInspectorViewerAppVersion.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/WebServices/WebLogService.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "Settings/AppConfig.h"

#include <iostream>

const std::string applicationName = "SmileInspectorViewer";
const std::string applicationVersion = APP_VERSION;
const std::string applicationCodeOrigin = SOURCE_BASE;

static void setupEnvironment()
{
    AppConfig::Files::setAppUI( "SmileInspectorViewerAppUI.json" );
    AppConfig::Files::setItems( "SmileInspectorViewerAppItems.json" );
    AppConfig::Files::setLayout( "SmileInspectorViewerAppLayout.json" );

#ifndef EMSCRIPTEN
    AppConfig::Files::setConfig( { "GeneralConfig.json", "SmileInspectorViewerAppConfig.json" } );
#else
    AppConfig::Files::setConfig(
        { "GeneralConfig.json", "SmileInspectorViewerAppConfig.json", "SmileInspectorViewerWasmConfig.json" } );
#endif // EMSCRIPTEN

    Application::setType( Utils::CaseType::Orthodontical );

    Application::setName( applicationName );
    Application::setVersion( applicationVersion );
}

#ifdef _WIN32

#include "MRViewer/MRConsoleWindows.h"

// This forces driver to use external GPU instead of built-in one.
extern "C" __declspec( dllexport ) DWORD NvOptimusEnablement = 0x00000001;
extern "C" __declspec( dllexport ) DWORD AmdPowerXpressRequestHighPerformance = 0x0;

extern "C" int WINAPI
WinMain( HINSTANCE /*hInstance*/, HINSTANCE /*hPrevInstance*/, char* /*lpCmdLine*/, int /*nCmdShow*/ )
{
    Utils::System::setupInitialLocale();

    setupEnvironment();

    auto args = MR::ConvertArgv();
    std::vector<char*> argv;
    argv.reserve( args.size() );
    for ( auto& arg : args )
        argv.push_back( arg.data() );

    int argc = int( argv.size() );

    bool showConsole = false;
    Logs::info( "argc = {}", argc );
    for ( int i = 0; i < argc; i++ )
    {
        if ( strcmp( argv[i], "-console" ) == 0 )
        {
            Logs::info( "\targc[{}] = {}", argc, argv[i] );
            showConsole = true;
            break;
        }
    }

    // Starts console if needed, free it on destructor
    MR::ConsoleRunner console( showConsole );

    MR::Viewer::LaunchParams launchParams;
    launchParams.showMRVersionInTitle = false;
    launchParams.enableTransparentBackground = true;
    launchParams.name = applicationName;
    launchParams.argc = argc;
    launchParams.argv = argv.data();

    MR::Viewer::parseLaunchParams( launchParams );

    AppConfig::Files::setConfigFromCommandLine( argc, argv.data() );

    const int viewerRc = MR::launchDefaultViewer(
        launchParams,
        SmileInspectorViewer::ViewerSetup( applicationVersion, applicationCodeOrigin, argc, argv.data() ) );
    // the logs of the session's end go out too
    WebServices::WebLogService::instance().stop( true );
    return viewerRc;
}
#else // Unix
int main( int argc, char** argv )
{
    setupEnvironment();

    MR::Viewer::LaunchParams launchParams;
    launchParams.showMRVersionInTitle = false;
    launchParams.enableTransparentBackground = true;
    launchParams.name = applicationName;
    launchParams.argc = argc;
    launchParams.argv = argv;

    MR::Viewer::parseLaunchParams( launchParams );

    // On wasm, apply the backend URLs the web frontend stored in localStorage as -config overrides
    // (empty off-web). Build the full argument list: incoming argv + these overrides.
    std::vector<char*> cfgArgv( argv, argv + argc );
    std::vector<std::string> localStorageArgs = WebServices::getWebServicesArgsFromLocalStorage();
    for ( auto& arg : localStorageArgs )
        cfgArgv.push_back( arg.data() );

    // Log the whole command line (incoming params + external overrides). The logger may not be ready
    // this early, so print to the console (routed to the browser console on wasm).
    {
        std::string cmdLine;
        for ( const char* arg : cfgArgv )
            cmdLine += ( cmdLine.empty() ? "" : " " ) + std::string( arg );
        std::cout << "Command line: " << cmdLine << std::endl;
    }

    AppConfig::Files::setConfigFromCommandLine( int( cfgArgv.size() ), cfgArgv.data() );

    const int viewerRc = MR::launchDefaultViewer(
        launchParams, SmileInspectorViewer::ViewerSetup( applicationVersion, applicationCodeOrigin, argc, argv ) );
    // the logs of the session's end go out too
    WebServices::WebLogService::instance().stop( true );
    return viewerRc;
}
#endif
