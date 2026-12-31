#include "RunScenarioMode.h"
#include "SmileInspectorConsoleHelp.h"
#include "SmileInspectorConsoleVersion.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/Console/ConsoleRun.h"
#include "DataModelUtils/Console/ConsoleScenario.h"
#include "DataModelUtils/Console/ConsoleTask.h"

#include "Settings/AppConfig.h"
#include "Utils/TaskLoopTimer.h"

#include "MRMesh/MRLog.h"
#include "MRMesh/MRSystem.h"

#include <spdlog/common.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

#include <chrono>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace
{

#ifdef _WIN32
// Ctrl+C held down repeats itself: only one after such pause is second
constexpr auto cCtrlRepeat = std::chrono::seconds( 1 );
constexpr int cKeysPollPeriodMs = 100;
// Nobody answers for so long: question is withdrawn
constexpr auto cAnswerTimeout = std::chrono::seconds( 30 );

enum class CtrlState
{
    None,
    Asked,
    Stopping
};

// Ctrl+C of user: each comes on thread of its own, answer on thread of timer
struct CtrlC
{
    std::mutex mutex;
    CtrlState state = CtrlState::None;
    // last event, repeats of held key included
    std::chrono::steady_clock::time_point pressedAt;
    std::chrono::steady_clock::time_point askedAt;
    // of log on screen, silent while question is there
    spdlog::level::level_enum screenLevel = spdlog::level::level_enum::warn;
    Utils::Platform::TaskLoopTimer keys;
};
#endif

#ifdef _WIN32
// argv of main is in the code page of the system: the arguments again, in UTF-8, as the application's WinMain takes
// them
std::vector<std::string> sUtf8Arguments()
{
    int count = 0;
    LPWSTR* wide = CommandLineToArgvW( GetCommandLineW(), &count );
    std::vector<std::string> arguments;
    if ( !wide )
        return arguments;
    arguments.reserve( count );
    for ( int i = 0; i < count; ++i )
        arguments.push_back( MR::Utf16ToUtf8( wide[i] ) );
    LocalFree( wide );
    return arguments;
}
#endif

#ifdef _WIN32
CtrlC& sCtrlC()
{
    static CtrlC ctrlC;
    return ctrlC;
}

// As crash does. Default handler ends threads and then waits in destructors of DLLs for their tasks: process hangs
void sEndProcess()
{
    TerminateProcess( GetCurrentProcess(), static_cast<UINT>( STATUS_CONTROL_C_EXIT ) );
}

void sStopAfterCase( CtrlC& ctrlC )
{
    ctrlC.state = CtrlState::Stopping;
    ConsoleTask::stopAfterCase();
    Logs::warn( "Console run: it stops after the case in work. Ctrl+C again ends it at once." );
}

// Window of console, wherever output of process goes
bool sTellUser( const std::string& text )
{
    std::ofstream window( "CONOUT$" );
    window << text << std::endl;
    return window.good();
}

// Level of log on screen alone, file goes on; returns previous one
spdlog::level::level_enum sSetScreenLogLevel( const spdlog::level::level_enum level )
{
    auto before = level;
    for ( const auto& sink : MR::Logger::instance().getSpdLogger()->sinks() )
        if ( const auto screen = std::dynamic_pointer_cast<spdlog::sinks::stdout_color_sink_mt>( sink ) )
        {
            before = screen->level();
            screen->set_level( level );
        }
    return before;
}

// Virtual code of key pressed since last call, whatever keyboard layout is; 0 - none
WORD sPressedKey()
{
    const HANDLE input = GetStdHandle( STD_INPUT_HANDLE );
    DWORD count = 0;
    while ( GetNumberOfConsoleInputEvents( input, &count ) && count > 0 )
    {
        INPUT_RECORD record{};
        if ( !ReadConsoleInputW( input, &record, 1, &count ) || count == 0 )
            return 0;
        const auto& key = record.Event.KeyEvent;
        // Ctrl alone has no character
        if ( record.EventType == KEY_EVENT && key.bKeyDown && key.uChar.UnicodeChar != 0 )
            return key.wVirtualKeyCode;
    }
    return 0;
}

// Run goes on while user thinks. Called till end of run: loop ended with its question could miss one asked meanwhile
bool sTakeAnswer()
{
    auto& ctrlC = sCtrlC();
    const std::lock_guard lock( ctrlC.mutex );
    if ( ctrlC.state != CtrlState::Asked )
        return true;
    const WORD key = sPressedKey();
    if ( key == 0 && std::chrono::steady_clock::now() - ctrlC.askedAt < cAnswerTimeout )
        return true;
    if ( key == 'K' )
        sEndProcess();
    sSetScreenLogLevel( ctrlC.screenLevel );
    if ( key == 'F' )
    {
        sStopAfterCase( ctrlC );
        return true;
    }
    ctrlC.state = CtrlState::None;
    sTellUser( key == 0 ? "No answer, the run goes on." : "The run goes on." );
    return true;
}

// False - no keyboard or window to ask in: run of service, script or CI
bool sAskUser( const ConsoleTask::CaseInWork& at )
{
    const HANDLE input = GetStdHandle( STD_INPUT_HANDLE );
    DWORD mode = 0;
    if ( !GetConsoleMode( input, &mode ) )
        return false;
    FlushConsoleInputBuffer( input );
    return sTellUser(
        fmt::format(
            "\nCtrl+C: {} of {} cases done, working on case {}.\n"
            "  [F] finish this case, save it and stop\n"
            "  [K] kill the run now: this case is lost, and a case of the CMS stays locked\n"
            "  any other key: go on",
            at.done, at.total, at.name ) );
}

BOOL WINAPI sOnCtrlEvent( const DWORD event )
{
    // logoff of any user is told to services too, and run under one goes on
    if ( event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT && event != CTRL_CLOSE_EVENT )
        return FALSE;
    auto& ctrlC = sCtrlC();
    const std::lock_guard lock( ctrlC.mutex );
    const auto now = std::chrono::steady_clock::now();
    const bool again = ctrlC.state != CtrlState::None;
    const bool repeated = again && now - ctrlC.pressedAt < cCtrlRepeat;
    ctrlC.pressedAt = now;
    if ( repeated && event != CTRL_CLOSE_EVENT )
        return TRUE;
    const auto at = ConsoleTask::caseInWork();
    // system waits few seconds for window being closed; without case in work there is nothing to finish
    if ( again || !at || event == CTRL_CLOSE_EVENT )
        sEndProcess();
    ctrlC.askedAt = now;
    ctrlC.screenLevel = sSetScreenLogLevel( spdlog::level::level_enum::off );
    if ( at && sAskUser( *at ) )
    {
        ctrlC.state = CtrlState::Asked;
        ctrlC.keys.start( sTakeAnswer, cKeysPollPeriodMs );
        return TRUE;
    }
    sSetScreenLogLevel( ctrlC.screenLevel );
    sStopAfterCase( ctrlC );
    return TRUE;
}

// Run that ended under question said how into file of log alone
void sTellEndUnderQuestion( const ConsoleTask::ExitCode code )
{
    auto& ctrlC = sCtrlC();
    ctrlC.keys.stop();
    const std::lock_guard lock( ctrlC.mutex );
    if ( ctrlC.state == CtrlState::Asked )
        sTellUser( fmt::format( "The run has ended, exit code {}.", static_cast<int>( code ) ) );
}
#endif

void sSetupConsoleEnvironment(
    const int argc, char** const argv, const spdlog::level::level_enum logLevel, const Json::Value& taskConfig )
{
    std::vector<std::string> configFiles = { "GeneralConfig.json", "SmileInspectorConsoleConfig.json" };
    AppConfig::Files::setConfig( std::move( configFiles ) );
    // the same -config.<path> <json> overrides the applications take, applied on top of the files just named
    AppConfig::Files::setConfigFromCommandLine( argc, argv, taskConfig );

    Application::setType( Utils::CaseType::Orthodontical );
    Application::setName( "SmileInspector" );
    // the version of the application it is built with: Configuration Service answers only a number
    Application::setVersion( APP_VERSION );
    Application::createAppFolders();

    // Same as MR::launchDefaultViewer: spdlog to console + rotating file under system temp Logs/ (MRLog_*.txt).
    MR::setupLoggerByDefault();
    Logs::setupConsoleLogLevel( logLevel );

    AppConfig::load( true, true );
}

// Flags of console itself, beside any scenario; keys of the same name in task
struct HostArgs
{
    std::optional<spdlog::level::level_enum> logLevel;
};

std::string sSetLogLevel( HostArgs& args, const std::string& level )
{
    if ( level == "trace" )
        args.logLevel = spdlog::level::level_enum::trace;
    else if ( level == "debug" )
        args.logLevel = spdlog::level::level_enum::debug;
    else if ( level == "info" )
        args.logLevel = spdlog::level::level_enum::info;
    else if ( level == "warn" )
        args.logLevel = spdlog::level::level_enum::warn;
    else if ( level == "error" )
        args.logLevel = spdlog::level::level_enum::err;
    else
        return "Unknown --log-level '" + level + "'. Use trace, debug, info, warn or error.";
    return {};
}

const std::vector<ConsoleTask::Option<HostArgs>>& sHostOptions()
{
    static const std::vector<ConsoleTask::Option<HostArgs>> options = {
        { .flag = "--log-level", .key = "log_level", .text = sSetLogLevel },
    };
    return options;
}

int sUsageError( const std::string& message )
{
    std::cerr << message << "\n" << SmileInspectorConsole::usage();
    return static_cast<int>( ConsoleTask::ExitCode::WrongArguments );
}

void sRegisterScenarios()
{
    ConsoleTask::registerConsoleScenario( ConsoleTask::makeNewScenario() );
    ConsoleTask::registerConsoleScenario( ConsoleTask::makeOpenScenario() );
    ConsoleTask::registerConsoleScenario( ConsoleTask::makeResetScenario() );
    ConsoleTask::registerConsoleScenario( ConsoleTask::makeSaveScenario() );
    ConsoleTask::registerConsoleScenario( ConsoleTask::makeCollisionsScenario() );
    ConsoleTask::registerConsoleScenario( ConsoleTask::makeAlveolarStatsScenario() );
    ConsoleTask::registerConsoleScenario( ConsoleTask::makeExportCasesScenario() );
    ConsoleTask::registerConsoleScenario( ConsoleTask::makeImportCasesScenario() );
    ConsoleTask::registerConsoleScenario( ConsoleTask::makeFastForwardScenario() );
    ConsoleTask::registerConsoleScenario( ConsoleTask::makeMatchingServiceScenario() );
}

} // namespace

int main( int argc, char** argv )
{
    Utils::System::setupInitialLocale();
#ifdef _WIN32
    SetConsoleCtrlHandler( sOnCtrlEvent, TRUE );
    // paths are taken as UTF-8 (PathUtils::stringToPath), as the application takes them
    auto utf8Arguments = sUtf8Arguments();
    std::vector<char*> utf8Argv;
    for ( auto& argument : utf8Arguments )
        utf8Argv.push_back( argument.data() );
    if ( !utf8Argv.empty() )
    {
        argc = int( utf8Argv.size() );
        argv = utf8Argv.data();
    }
#endif

    sRegisterScenarios();
    ConsoleTask::RunArgs runArgs;
    ConsoleTask::findRunScenario( argc, argv, runArgs );
    HostArgs host;
    for ( int i = 1; i < argc; ++i )
    {
        const std::string a = argv[i];
        if ( a == "-h" || a == "--help" )
        {
            std::cout << SmileInspectorConsole::usage();
            return 0;
        }
        if ( a.starts_with( "-config." ) )
        {
            // value follows; both are read by setConfigFromCommandLine
            ++i;
            continue;
        }
        const auto taken = ConsoleTask::takeRunArg( argc, argv, i, runArgs );
        if ( !taken )
            return sUsageError( taken.error() );
        if ( *taken )
            continue;
        const auto option = ConsoleTask::takeOption( argc, argv, i, sHostOptions(), host );
        if ( !option )
            return sUsageError( option.error() );
        if ( !*option )
            return sUsageError( "Unknown argument: " + a );
    }
    if ( !ConsoleTask::isRunAsked( runArgs ) )
        return sUsageError( "no mode given" );
    // flag of console beside task wins over its key
    const auto readHostTask = [&host]( ConsoleTask::Reader& task, std::vector<std::string>& known )
    {
        HostArgs fromTask;
        ConsoleTask::readOptions( task, sHostOptions(), fromTask, known );
        if ( !host.logLevel )
            host.logLevel = fromTask.logLevel;
    };
    if ( const auto finished = ConsoleTask::finishRunArgs( runArgs, readHostTask ); !finished )
        return sUsageError( finished.error() );

    // loop of main thread before anything is posted to it: setup starts services that do
    ConsoleTask::Loop loop;
    // quiet by default: a batch over eighty cases should not spew
    sSetupConsoleEnvironment(
        argc, argv, host.logLevel.value_or( spdlog::level::level_enum::warn ), ConsoleTask::runConfig() );
    const auto code = SmileInspectorConsole::runScenario( std::move( runArgs.request ), loop );
#ifdef _WIN32
    sTellEndUnderQuestion( code );
#endif
    return static_cast<int>( code );
}
