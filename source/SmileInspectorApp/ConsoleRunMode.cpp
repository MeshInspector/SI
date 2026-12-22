// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ConsoleRunMode.h"

#include "ScreenshotsScenario.h"

#include "DataModelUtils/Console/ConsoleRun.h"
#include "DataModelUtils/Console/ConsoleScenario.h"
#include "DataModelUtils/Console/ConsoleTask.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "Utils/FatalErrors.h"
#include "Utils/Logs.h"
#include "Utils/TaskLoopTimer.h"

#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace
{

// Settle window/DPI/ribbon before workflow, else font-atlas rebuild races with rendering and crashes ImGui
constexpr int cSettleMs = 2000;

enum class WinMode
{
    // Hide (default): hidden window with real GL context (workflow needs frame loop + ImGui). NoWindow is not
    // supported, so it is not offered
    Hide,
    Show
};

// --run of this application, one per process; run itself is ConsoleTask's
struct AppRun
{
    std::optional<ConsoleTask::RunRequest> request; // cleared when scenario starts
    bool requested = false;
    WinMode windowMode = WinMode::Hide;
    // application hands its main thread over before run starts
    std::optional<Threading::MainThread> mainThread;
    Utils::Platform::TaskLoopTimer settleTimer;
};

AppRun& sAppRun()
{
    static AppRun run;
    return run;
}

// Exit now, skipping viewer/global teardown which can std::terminate under software GL after successful run
[[noreturn]] void sExitProcess( const ConsoleTask::ExitCode code )
{
    Logs::flush();
#ifdef _WIN32
    // _Exit still runs static destructors of every DLL, and plugin's task_group waits there for task whose thread
    // ExitProcess has already killed - run hangs after it finished. TerminateProcess detaches no DLL
    TerminateProcess( GetCurrentProcess(), static_cast<UINT>( code ) );
#endif
    std::_Exit( static_cast<int>( code ) );
}

// Steps start cSettleMs later, posted to main thread: window draws on its own meanwhile, no frame is forced
void sSettleBeforeWorkflow( std::function<void()> next )
{
    Logs::info( "Console run: letting the UI settle before the workflow." );
    auto& run = sAppRun();
    run.settleTimer.start(
        [mainThread = *run.mainThread, next = std::move( next )]()
        {
            mainThread.post( next );
            return false;
        },
        cSettleMs );
}

// Scenarios this application runs; registry is its own, scenario it does not register is unknown to it
void sRegisterScenarios()
{
    static const bool registered = []()
    {
        ConsoleTask::registerConsoleScenario( ConsoleTask::makeNewScenario() );
        ConsoleTask::registerConsoleScenario( ConsoleTask::makeOpenScenario() );
        ConsoleTask::registerConsoleScenario( ConsoleTask::makeResetScenario() );
        ConsoleTask::registerConsoleScenario( ConsoleTask::makeSaveScenario() );
        ConsoleTask::registerConsoleScenario( ConsoleTask::makeCollisionsScenario() );
        ConsoleTask::registerConsoleScenario( ConsoleTask::makeAlveolarStatsScenario() );
        ConsoleTask::registerConsoleScenario( ConsoleTask::makeImportCasesScenario() );
        ConsoleTask::registerConsoleScenario( ConsoleTask::makeFastForwardScenario() );
        ConsoleTask::registerConsoleScenario( ConsoleTask::makeMatchingServiceScenario() );
        ConsoleTask::registerConsoleScenario( SmileInspectorApp::makeScreenshotsScenario() );
        return true;
    }();
    (void)registered;
}

// Once app is initialized - else workflow plugins report "Application is not initialized"
void sStartRun()
{
    auto& run = sAppRun();
    if ( !run.request )
        return;
    ConsoleTask::RunRequest request = std::move( *run.request );
    run.request.reset();
    ConsoleTask::startRun( std::move( request ) );
}

} // namespace

namespace SmileInspectorApp
{

bool consumeConsoleRunArgs( int& argc, char** argv, std::string& err )
{
    err.clear();
    sRegisterScenarios();
    auto& run = sAppRun();
    run.request.reset();
    run.requested = false;

    ConsoleTask::RunArgs runArgs;
    ConsoleTask::findRunScenario( argc, argv, runArgs );
    const bool screenshotsFlag = std::any_of(
        argv + 1, argv + argc, []( const char* arg ) { return ConsoleTask::matchesFlag( arg, SCREENSHOTS_FLAG ); } );
    if ( screenshotsFlag && !runArgs.scenario )
        runArgs.scenario = ConsoleTask::findConsoleScenario( "screenshots" );
    bool windowModeGiven = false;
    int out = 1; // keep argv[0]
    for ( int i = 1; i < argc; ++i )
    {
        const std::string_view arg = argv[i];
        // short of --run screenshots --cases-root <dir>
        if ( ConsoleTask::matchesFlag( arg, SCREENSHOTS_FLAG ) )
        {
            const auto value = ConsoleTask::takeFlagValue( argc, argv, i, SCREENSHOTS_FLAG );
            if ( !value )
            {
                err = value.error();
                return false;
            }
            auto& request = runArgs.request;
            if ( !request.scenario.empty() && request.scenario != "screenshots" )
            {
                err = fmt::format( "Use only one scenario: '{}' and 'screenshots' were given.", request.scenario );
                return false;
            }
            request.scenario = "screenshots";
            request.casesRoot = ConsoleTask::pathOf( *value );
            runArgs.runGiven = runArgs.anyGiven = runArgs.scenarioFlagGiven = true;
            continue;
        }
        // window is this application's: flag only, never in task
        if ( ConsoleTask::matchesFlag( arg, "--window-mode" ) )
        {
            const auto value = ConsoleTask::takeFlagValue( argc, argv, i, "--window-mode" );
            if ( !value )
            {
                err = value.error();
                return false;
            }
            if ( *value == "show" )
                run.windowMode = WinMode::Show;
            else if ( *value == "hide" )
                run.windowMode = WinMode::Hide;
            else
            {
                err = "Invalid --window-mode '" + *value +
                    "'. Use show | hide (nowindow is not supported: the workflow needs a real GL context).";
                return false;
            }
            windowModeGiven = true;
            continue;
        }
        const auto taken = ConsoleTask::takeRunArg( argc, argv, i, runArgs );
        if ( !taken )
        {
            err = taken.error();
            return false;
        }
        if ( !*taken )
            argv[out++] = argv[i];
    }
    argc = out;

    if ( !ConsoleTask::isRunAsked( runArgs ) )
    {
        // console flag given without --run (e.g. typo in scenario name): fail loudly, like other modes
        if ( runArgs.anyGiven || windowModeGiven )
        {
            err = "console-run flags were given without --run <scenario> or --task <task.json>.";
            return false;
        }
        return true;
    }
    // flags of viewer have one dash: one with two that run did not take belongs to no one
    for ( int i = 1; i < argc; ++i )
    {
        if ( std::string_view( argv[i] ).starts_with( "--" ) )
        {
            err = "Unknown argument beside a run: " + std::string( argv[i] );
            return false;
        }
    }
    if ( const auto finished = ConsoleTask::finishRunArgs( runArgs ); !finished )
    {
        err = finished.error();
        return false;
    }
    run.request = std::move( runArgs.request );
    run.requested = true;
    return true;
}

bool hasConsoleRunRequest()
{
    return sAppRun().requested;
}

bool consoleRunShowsWindow()
{
    const auto& run = sAppRun();
    return run.request && run.windowMode == WinMode::Show;
}

void scheduleConsoleRunIfNeeded()
{
    auto& run = sAppRun();
    if ( !run.requested )
        return;
    // Start of application signs in with it, unattended, never with saved token then: session of arguments is one
    // preload waits for, and no sign-in form is ever drawn
    if ( run.request )
        WebServices::setStartupSession( run.request->session );
    if ( !run.mainThread )
        MLHelpers::fatalError( "Console run: application has not handed its main thread over" );
    ConsoleTask::setRunHost(
        { .mainThread = *run.mainThread, .beforeWorkflow = sSettleBeforeWorkflow, .exit = sExitProcess } );
    ConsoleTask::whenAccountReady( *run.mainThread, sStartRun, ConsoleTask::endRun );
}

void setConsoleRunMainThread( const Threading::MainThread& mainThread )
{
    sAppRun().mainThread = mainThread;
}

const Json::Value& consoleRunConfig()
{
    return ConsoleTask::runConfig();
}

std::optional<int> consoleRunExitCode()
{
    const auto code = ConsoleTask::runExitCode();
    return code ? std::optional<int>( static_cast<int>( *code ) ) : std::nullopt;
}

} // namespace SmileInspectorApp

#endif // !__EMSCRIPTEN__
