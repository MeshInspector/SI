#include "SmileInspectorPatientViewer.h"

#include "SmileInspectorViewerAppVersion.h"

#include "DataModelUtils/Application.h"

#include "Settings/AppConfig.h"

#include <iostream>

const std::string applicationName = "Treatment Plan Viewer";
const std::string applicationVersion = APP_VERSION;
const std::string applicationCodeOrigin = SOURCE_BASE;

static void setupEnvironment()
{
    AppConfig::Files::setAppUI( "SmileInspectorPatientViewerAppUI.json" );
    AppConfig::Files::setItems( "SmileInspectorPatientViewerAppItems.json" );
    AppConfig::Files::setLayout( "SmileInspectorPatientViewerAppLayout.json" );

#ifndef EMSCRIPTEN
    AppConfig::Files::setConfig( { "GeneralConfig.json", "SmileInspectorPatientViewerAppConfig.json" } );
#else
    AppConfig::Files::setConfig(
        { "GeneralConfig.json", "SmileInspectorPatientViewerAppConfig.json",
          "SmileInspectorPatientViewerWasmConfig.json" } );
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

    return MR::launchDefaultViewer(
        launchParams,
        SmileInspectorViewer::ViewerSetup( applicationVersion, applicationCodeOrigin, argc, argv.data() ) );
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

    AppConfig::Files::setConfigFromCommandLine( argc, argv );

    return MR::launchDefaultViewer(
        launchParams, SmileInspectorViewer::ViewerSetup( applicationVersion, applicationCodeOrigin, argc, argv ) );
}
#endif
