#include "SmileInspectorViewerSetup.h"

#include "AlveolarStatsBatchMode.h"
#include "ConsoleRunMode.h"
#include "ExportForMlBatchMode.h"
#include "ImportCasesBatchMode.h"
#include "ScreenshotsBatchMode.h"
#include "SmileInspectorVersion.h"

#ifndef EMSCRIPTEN
#include "SmileInspectorPlugins/SmileSplashWindow.h"
#endif

#include "DataModelUtils/Application.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/WebServices/ProcessDeepLinkMac.h"
#include "DataModelUtils/WebServices/WebLogService.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "Settings/AppConfig.h"

#include <iostream>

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

    std::string importCasesBatchErr;
    if ( !SmileInspectorApp::consumeImportCasesBatchArgs( argc, argv.data(), importCasesBatchErr ) )
    {
        std::cerr << importCasesBatchErr << '\n';
        return 2;
    }

    std::string screenshotsBatchErr;
    if ( !SmileInspectorApp::consumeScreenshotsBatchArgs( argc, argv.data(), screenshotsBatchErr ) )
    {
        std::cerr << screenshotsBatchErr << '\n';
        return 2;
    }
    std::string exportForMlBatchErr;
    if ( !SmileInspectorApp::consumeExportForMlBatchArgs( argc, argv.data(), exportForMlBatchErr ) )
    {
        std::cerr << exportForMlBatchErr << '\n';
        return 2;
    }
    std::string alveolarStatsBatchErr;
    if ( !SmileInspectorApp::consumeAlveolarStatsBatchArgs( argc, argv.data(), alveolarStatsBatchErr ) )
    {
        std::cerr << alveolarStatsBatchErr << '\n';
        return 2;
    }
    std::string consoleRunErr;
    if ( !SmileInspectorApp::consumeConsoleRunArgs( argc, argv.data(), consoleRunErr ) )
    {
        std::cerr << consoleRunErr << '\n';
        return 2;
    }
    const int batchRequests = SmileInspectorApp::hasImportCasesBatchRequest() +
        SmileInspectorApp::hasScreenshotsBatchRequest() + SmileInspectorApp::hasExportForMlBatchRequest() +
        SmileInspectorApp::hasAlveolarStatsBatchRequest() + SmileInspectorApp::hasConsoleRunRequest();
    if ( batchRequests > 1 )
    {
        std::cerr << "Use only one of --import-cases / --screenshots / --export-for-ml / --alveolar-stats / --run.\n";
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
    SmileInspectorApp::scheduleImportCasesBatchIfNeeded( Threading::MainThread::viewer() );
    SmileInspectorApp::scheduleScreenshotsBatchIfNeeded( Threading::MainThread::viewer() );
    SmileInspectorApp::scheduleExportForMlBatchIfNeeded( Threading::MainThread::viewer() );
    SmileInspectorApp::scheduleAlveolarStatsBatchIfNeeded( Threading::MainThread::viewer() );
    SmileInspectorApp::setConsoleRunMainThread( Threading::MainThread::viewer() );
    SmileInspectorApp::scheduleConsoleRunIfNeeded();

    const int viewerRc = MR::launchDefaultViewer(
        launchParams,
        SmileInspectorApp::ViewerSetup(
            applicationVersion, applicationCodeOrigin, argc, argv.data(),
            !SmileInspectorApp::hasConsoleRunRequest() ) );
    // the logs of the session's end go out too
    WebServices::WebLogService::instance().stop( true );
    if ( const auto consoleRc = SmileInspectorApp::consoleRunExitCode() )
        return *consoleRc;
    // A console run was requested but never reported success/failure (crash or abnormal exit): treat as failure so a
    // requested run returns 0 only when it explicitly succeeded.
    if ( SmileInspectorApp::hasConsoleRunRequest() )
        return static_cast<int>( SmileInspectorApp::ConsoleRunExitCode::NotCompleted );
    return viewerRc;
}
#else // Unix
int main( int argc, char** argv )
{
    Utils::System::setupInitialLocale();
    setupEnvironment();

    std::string importCasesBatchErr;
    if ( !SmileInspectorApp::consumeImportCasesBatchArgs( argc, argv, importCasesBatchErr ) )
    {
        std::cerr << importCasesBatchErr << '\n';
        return 2;
    }

    std::string screenshotsBatchErr;
    if ( !SmileInspectorApp::consumeScreenshotsBatchArgs( argc, argv, screenshotsBatchErr ) )
    {
        std::cerr << screenshotsBatchErr << '\n';
        return 2;
    }
    std::string exportForMlBatchErr;
    if ( !SmileInspectorApp::consumeExportForMlBatchArgs( argc, argv, exportForMlBatchErr ) )
    {
        std::cerr << exportForMlBatchErr << '\n';
        return 2;
    }
    std::string alveolarStatsBatchErr;
    if ( !SmileInspectorApp::consumeAlveolarStatsBatchArgs( argc, argv, alveolarStatsBatchErr ) )
    {
        std::cerr << alveolarStatsBatchErr << '\n';
        return 2;
    }
    // --run: desktop only, wasm has no command line to ask for it
    bool consoleRun = false;
#ifndef __EMSCRIPTEN__
    std::string consoleRunErr;
    if ( !SmileInspectorApp::consumeConsoleRunArgs( argc, argv, consoleRunErr ) )
    {
        std::cerr << consoleRunErr << '\n';
        return 2;
    }
    consoleRun = SmileInspectorApp::hasConsoleRunRequest();
#endif
    const int batchRequests = SmileInspectorApp::hasImportCasesBatchRequest() +
        SmileInspectorApp::hasScreenshotsBatchRequest() + SmileInspectorApp::hasExportForMlBatchRequest() +
        SmileInspectorApp::hasAlveolarStatsBatchRequest() + consoleRun;
    if ( batchRequests > 1 )
    {
        std::cerr << "Use only one of --import-cases / --screenshots / --export-for-ml / --alveolar-stats / --run.\n";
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
#else
    AppConfig::Files::setConfigFromCommandLine( int( cfgArgv.size() ), cfgArgv.data() );
#endif
    SmileInspectorApp::scheduleImportCasesBatchIfNeeded( Threading::MainThread::viewer() );
    SmileInspectorApp::scheduleScreenshotsBatchIfNeeded( Threading::MainThread::viewer() );
    SmileInspectorApp::scheduleExportForMlBatchIfNeeded( Threading::MainThread::viewer() );
    SmileInspectorApp::scheduleAlveolarStatsBatchIfNeeded( Threading::MainThread::viewer() );

    const int viewerRc = MR::launchDefaultViewer(
        launchParams,
        SmileInspectorApp::ViewerSetup( applicationVersion, applicationCodeOrigin, argc, argv, !consoleRun ) );
    // the logs of the session's end go out too
    WebServices::WebLogService::instance().stop( true );
#ifndef __EMSCRIPTEN__
    if ( const auto consoleRc = SmileInspectorApp::consoleRunExitCode() )
        return *consoleRc;
    // A console run was requested but never reported success/failure (crash or abnormal exit): treat as failure so a
    // requested run returns 0 only when it explicitly succeeded.
    if ( consoleRun )
        return static_cast<int>( SmileInspectorApp::ConsoleRunExitCode::NotCompleted );
#endif
    return viewerRc;
}
#endif
