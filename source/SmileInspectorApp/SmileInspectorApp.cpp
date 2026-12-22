#include "SmileInspectorViewerSetup.h"

#include "ConsoleRunMode.h"
#include "SmileInspectorVersion.h"

#ifndef __EMSCRIPTEN__
#include "ScreenshotsBatchMode.h"
#endif

#ifndef EMSCRIPTEN
#include "SmileInspectorPlugins/SmileSplashWindow.h"
#endif

#include "DataModelUtils/Application.h"
#include "DataModelUtils/Console/ConsoleTask.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/WebServices/ProcessDeepLinkMac.h"
#include "DataModelUtils/WebServices/WebLogService.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "Settings/AppConfig.h"

#include <iostream>
#include <string_view>
#include <utility>

const std::string applicationName = "SmileInspector";
const std::string applicationVersion = APP_VERSION;
const std::string applicationCodeOrigin = SOURCE_BASE;

void setupEnvironment()
{
#ifndef EMSCRIPTEN
    std::vector<std::string> files = { "GeneralConfig.json", "SmileInspectorAppConfig.json" };
    AppConfig::Files::setConfig( std::move( files ) );
#else
    std::vector<std::string> files = {
        "GeneralConfig.json", "SmileInspectorAppConfig.json", "SmileInspectorWasmConfig.json" };
    AppConfig::Files::setConfig( std::move( files ) );
#endif // EMSCRIPTEN

    Application::setType( Utils::CaseType::Orthodontical );

    Application::setName( applicationName );
    Application::setVersion( applicationVersion );
}

#ifndef __EMSCRIPTEN__
namespace
{

// Old batch flag, now a scenario: an old script that still asks for it is told the run that replaced it, rather than
// the flag passed to the viewer and the window opened instead. Empty - none is asked for
std::string sMovedBatchMode( const int argc, char** argv )
{
    constexpr std::pair<std::string_view, std::string_view> cMoved[] = {
        { "--import-cases", "--run import-cases --cases-root <dir>" },
        { "--export-for-ml", "--run save --no-sign-in --cases-root <dir> --export-folder <dir>/ml-export --ml-basis" },
        { "--alveolar-stats", "--run alveolar-stats --no-sign-in --cases-root <dir>" } };
    for ( int i = 1; i < argc; ++i )
        for ( const auto& [flag, run] : cMoved )
            if ( argv[i] == flag )
                return std::string( flag ) + " is a scenario now: " + std::string( run ) +
                    ", here or in SmileInspectorConsole.";
    return {};
}

// --run draws its window as it asked, hidden by default; plugin dialogs stay inside it, not in OS windows of their own
void sApplyConsoleRunWindow( MR::LaunchParams& launchParams )
{
    if ( !SmileInspectorApp::hasConsoleRunRequest() )
        return;
    launchParams.windowMode =
        SmileInspectorApp::consoleRunShowsWindow() ? MR::LaunchParams::Show : MR::LaunchParams::Hide;
    launchParams.multiViewport = false;
}

} // namespace
#endif

#ifdef _WIN32

#include "DataModelUtils/WebServices/ProcessDeepLinkWin.h"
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

    if ( const auto moved = sMovedBatchMode( argc, argv.data() ); !moved.empty() )
    {
        std::cerr << moved << '\n';
        return 2;
    }
    std::string screenshotsBatchErr;
    if ( !SmileInspectorApp::consumeScreenshotsBatchArgs( argc, argv.data(), screenshotsBatchErr ) )
    {
        std::cerr << screenshotsBatchErr << '\n';
        return 2;
    }
    std::string consoleRunErr;
    if ( !SmileInspectorApp::consumeConsoleRunArgs( argc, argv.data(), consoleRunErr ) )
    {
        std::cerr << consoleRunErr << '\n';
        return 2;
    }
    const int batchRequests =
        SmileInspectorApp::hasScreenshotsBatchRequest() + SmileInspectorApp::hasConsoleRunRequest();
    if ( batchRequests > 1 )
    {
        std::cerr << "Use only one of --screenshots / --run.\n";
        return 2;
    }

    const auto sharedMemoryName = WebServices::deepLinkSharedMemoryName( applicationName );

    // A process the browser started through a deep link: a sign-in link saves the token, notifies the running
    // instance and exits here; so does a "case" link when an instance that takes it runs, otherwise this run opens it
    if ( WebServices::processDeepLink( argc, argv.data(), sharedMemoryName, applicationName ) )
        return 0;
    // a case link started while this run goes on comes here; a batch run leaves them to an interactive one
    if ( batchRequests == 0 )
        WebServices::acceptCaseLinks( sharedMemoryName );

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
    sApplyConsoleRunWindow( launchParams );

    AppConfig::Files::setConfigFromCommandLine( argc, argv.data(), SmileInspectorApp::consoleRunConfig() );
    SmileInspectorApp::scheduleScreenshotsBatchIfNeeded( Threading::MainThread::viewer() );
    SmileInspectorApp::setConsoleRunMainThread( Threading::MainThread::viewer() );
    SmileInspectorApp::scheduleConsoleRunIfNeeded();

    const int viewerRc = MR::launchDefaultViewer(
        launchParams,
        SmileInspectorApp::ViewerSetup(
            applicationVersion, applicationCodeOrigin, argc, argv.data(),
            !SmileInspectorApp::hasConsoleRunRequest() ) );
    WebServices::stopDeepLinkListener();
    // the logs of the session's end go out too
    WebServices::WebLogService::instance().stop( true );
    if ( const auto consoleRc = SmileInspectorApp::consoleRunExitCode() )
        return *consoleRc;
    if ( const auto screenshotsRc = SmileInspectorApp::screenshotsBatchExitCode() )
        return *screenshotsRc;
    // A console run was requested but never reported success/failure (crash or abnormal exit): treat as failure so a
    // requested run returns 0 only when it explicitly succeeded.
    if ( SmileInspectorApp::hasConsoleRunRequest() )
        return static_cast<int>( ConsoleTask::ExitCode::NotCompleted );
    return viewerRc;
}
#else // Unix
int main( int argc, char** argv )
{
    Utils::System::setupInitialLocale();
    setupEnvironment();

    // --screenshots and --run: desktop only, wasm has no command line to ask for them
    bool consoleRun = false;
    int batchRequests = 0;
#ifndef __EMSCRIPTEN__
    if ( const auto moved = sMovedBatchMode( argc, argv ); !moved.empty() )
    {
        std::cerr << moved << '\n';
        return 2;
    }
    std::string screenshotsBatchErr;
    if ( !SmileInspectorApp::consumeScreenshotsBatchArgs( argc, argv, screenshotsBatchErr ) )
    {
        std::cerr << screenshotsBatchErr << '\n';
        return 2;
    }
    std::string consoleRunErr;
    if ( !SmileInspectorApp::consumeConsoleRunArgs( argc, argv, consoleRunErr ) )
    {
        std::cerr << consoleRunErr << '\n';
        return 2;
    }
    consoleRun = SmileInspectorApp::hasConsoleRunRequest();
    batchRequests = SmileInspectorApp::hasScreenshotsBatchRequest() + consoleRun;
#endif
    if ( batchRequests > 1 )
    {
        std::cerr << "Use only one of --screenshots / --run.\n";
        return 2;
    }

#if defined( __APPLE__ ) && !defined( VIEWER_ONLY )
    // before the window: macOS hands the link that launched the application while it finishes launching. A batch run
    // leaves links to an interactive one
    if ( batchRequests == 0 )
        WebServices::receiveDeepLinks();
#endif

    MR::Viewer::LaunchParams launchParams;
    launchParams.showMRVersionInTitle = false;
    launchParams.enableTransparentBackground = true;
    launchParams.name = applicationName;
    launchParams.argc = argc;
    launchParams.argv = argv;
    // Multi-viewport is broken on X11: a modal gets its own OS window and never receives input. MeshLib detects
    // this only with GLFW >= 3.4 (Ubuntu 24.04 ships 3.3); macOS and wasm already disable it on their own.
    launchParams.multiViewport = false;

    MR::Viewer::parseLaunchParams( launchParams );

    // On wasm, apply the backend URLs the web frontend stored in localStorage as -config overrides
    // (empty off-web). Build the full argument list: incoming argv + these overrides.
    std::vector<char*> cfgArgv( argv, argv + argc );
    std::vector<std::string> localStorageArgs = WebServices::getWebServicesArgsFromLocalStorage();
    for ( auto& arg : localStorageArgs )
        cfgArgv.push_back( arg.data() );

    {
        std::string cmdLine;
        for ( const char* arg : cfgArgv )
            cmdLine += ( cmdLine.empty() ? "" : " " ) + std::string( arg );
        std::cout << "Command line: " << cmdLine << std::endl;
    }

#ifndef __EMSCRIPTEN__
    sApplyConsoleRunWindow( launchParams );
    AppConfig::Files::setConfigFromCommandLine(
        int( cfgArgv.size() ), cfgArgv.data(), SmileInspectorApp::consoleRunConfig() );
    SmileInspectorApp::setConsoleRunMainThread( Threading::MainThread::viewer() );
    SmileInspectorApp::scheduleConsoleRunIfNeeded();
    SmileInspectorApp::scheduleScreenshotsBatchIfNeeded( Threading::MainThread::viewer() );
#else
    AppConfig::Files::setConfigFromCommandLine( int( cfgArgv.size() ), cfgArgv.data() );
#endif

    const int viewerRc = MR::launchDefaultViewer(
        launchParams,
        SmileInspectorApp::ViewerSetup( applicationVersion, applicationCodeOrigin, argc, argv, !consoleRun ) );
    // the logs of the session's end go out too
    WebServices::WebLogService::instance().stop( true );
#ifndef __EMSCRIPTEN__
    if ( const auto consoleRc = SmileInspectorApp::consoleRunExitCode() )
        return *consoleRc;
    if ( const auto screenshotsRc = SmileInspectorApp::screenshotsBatchExitCode() )
        return *screenshotsRc;
    // A console run was requested but never reported success/failure (crash or abnormal exit): treat as failure so a
    // requested run returns 0 only when it explicitly succeeded.
    if ( consoleRun )
        return static_cast<int>( ConsoleTask::ExitCode::NotCompleted );
#endif
    return viewerRc;
}
#endif
