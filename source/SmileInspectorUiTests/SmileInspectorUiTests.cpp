#include "GuiThread.h"

#include "DataModelUtils/Application.h"

#include "Settings/AppConfig.h"

#include "MRMesh/MRLog.h"
#include "MRViewer/MRCommandLoop.h"

#include <gtest/gtest.h>
#include "SmileInspectorApp/SmileInspectorVersion.h"
#include "SmileInspectorApp/SmileInspectorViewerSetup.h"
#include <spdlog/sinks/stdout_color_sinks.h>
#include <tbb/task_group.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

// Starts the real application, as SmileInspectorApp's main does, and runs the gtest UI tests against it once it has
// initialized. The --gtest_* arguments are gtest's; the rest goes to the application.

// This forces driver to use external GPU instead of built-in one.
extern "C" __declspec( dllexport ) DWORD NvOptimusEnablement = 0x00000001;
extern "C" __declspec( dllexport ) DWORD AmdPowerXpressRequestHighPerformance = 0x0;

namespace
{

const std::string cApplicationName = "SmileInspector";
const std::string cApplicationVersion = APP_VERSION;
const std::string cApplicationCodeOrigin = SOURCE_BASE;

// A copy of setupEnvironment() in SmileInspectorApp/SmileInspectorApp.cpp, kept there untouched: the tests must start
// the very same application, so a change made there has to be made here too.
void setupEnvironment()
{
    AppConfig::Files::setConfig( { "GeneralConfig.json", "SmileInspectorAppConfig.json" } );

    Application::setType( Utils::CaseType::Orthodontical );

    Application::setName( cApplicationName );
    Application::setVersion( cApplicationVersion );
}

// Initialization waits for the sign-in and the web configuration, which can take a while on a cold start.
constexpr auto cInitializationTimeout = std::chrono::minutes( 3 );

// Set before main runs, so the startup time below covers all of it.
const auto cProcessStart = std::chrono::steady_clock::now();

// Puts the startup time of the application into the xml report, as the property app_startup_seconds of <testsuites>:
// all the tests share one application, so their own times leave it out.
class StartupTime : public ::testing::Environment
{
public:
    explicit StartupTime( double seconds ) : seconds_( seconds ) {}
    void SetUp() override
    {
        ::testing::Test::RecordProperty( "app_startup_seconds", fmt::format( "{:.3f}", seconds_ ) );
    }
private:
    double seconds_;
};

// The console is gtest's: keep only the application's warnings and errors there. The log file keeps everything.
void quietConsoleLog()
{
    for ( const auto& sink : MR::Logger::instance().getSpdLogger()->sinks() )
        if ( std::dynamic_pointer_cast<spdlog::sinks::stdout_color_sink_mt>( sink ) )
            sink->set_level( spdlog::level::warn );
}

// Messages of the runner go through printf, as gtest's do: MeshLib redirects std::cout and std::cerr into its log.
void runAllTests()
{
    if ( !SmileInspectorUiTests::waitOnGui( [] { return Application::isInitialized(); }, cInitializationTimeout ) )
    {
        std::fprintf( stderr, "The application did not initialize in time - is anybody signed in?\n" );
        SmileInspectorUiTests::exitNow( static_cast<int>( SmileInspectorUiTests::ExitCode::NotInitialized ) );
    }
    const double startup = std::chrono::duration<double>( std::chrono::steady_clock::now() - cProcessStart ).count();
    ::testing::AddGlobalTestEnvironment( new StartupTime( startup ) ); // gtest owns it
    quietConsoleLog();
    std::printf( "Application started in %.1f s\n", startup );
    std::printf( "Application log: %s\n", PathUtils::pathToString( MR::Logger::instance().getLogFileName() ).c_str() );
    SmileInspectorUiTests::exitNow( RUN_ALL_TESTS() );
}

} // namespace

int main( int argc, char** argv )
{
    Utils::System::setupInitialLocale();
    setupEnvironment();

    // Looked up before gtest takes it out of argv: the gtest dll does not export its flags to read them afterwards.
    bool listOnly = false;
    for ( int i = 1; i < argc; ++i )
        if ( std::strcmp( argv[i], "--gtest_list_tests" ) == 0 )
            listOnly = true;

    // takes the --gtest_* arguments out of argv; the rest goes to the application
    ::testing::InitGoogleTest( &argc, argv );
    if ( listOnly )
        return RUN_ALL_TESTS(); // lists the tests without starting the application

    MR::Viewer::LaunchParams launchParams;
    launchParams.showMRVersionInTitle = false;
    launchParams.enableTransparentBackground = true;
    launchParams.name = cApplicationName;
    launchParams.argc = argc;
    launchParams.argv = argv;
    MR::Viewer::parseLaunchParams( launchParams );

    // No autosave in a test run: it would restore a backup of the user's own SmileInspector behind a modal no test
    // expects. Put before the command line, where the later value of a key wins, so `-config.… true` turns it on.
    std::string autosaveKey = "-config.technical.Plugins.Autosave.active";
    std::string autosaveValue = "false";
    std::vector<char*> configArgs = { argv[0], autosaveKey.data(), autosaveValue.data() };
    configArgs.insert( configArgs.end(), argv + 1, argv + argc );
    AppConfig::Files::setConfigFromCommandLine( int( configArgs.size() ), configArgs.data() );

    MR::CommandLoop::appendCommand(
        []
        {
            // Never destroyed: the run ends in exitNow, and a window closed by hand must not have the static teardown
            // wait for tests that are blocked on the main thread.
            static auto* tasks = new tbb::task_group;
            tasks->run( runAllTests );
        },
        MR::CommandLoop::StartPosition::AfterWindowAppear );

    MR::launchDefaultViewer(
        launchParams, SmileInspectorApp::ViewerSetup( cApplicationVersion, cApplicationCodeOrigin, argc, argv ) );
    std::fprintf( stderr, "The application closed before the tests finished.\n" );
    return static_cast<int>( SmileInspectorUiTests::ExitCode::NotCompleted );
}
