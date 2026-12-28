#include "RunScenarioMode.h"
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
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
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

constexpr const char* cUsage = R"(SmileInspectorConsole - headless case tooling (no GUI).

Any mode takes any case: --case <case.zip>, --cases-root <dir>, --case-id <cms id>, --case-ids <id,id,...>, or
  --upper-scan / --lower-scan. A mode that stores the case (-new, -open, -reset, -export-cases) saves it into --out-dir <dir>, to the
  CMS with --upload-result (--create-cms-case for a case that is not there), or both; a case file given neither is
  saved in place. Several cases go one by one, one that fails does not stop the others.

Mode 1 - case file of a NEW case, made of jaw scans (same pipeline as NewCasePlugin: prepareScans + createCaseFromScans):
  SmileInspectorConsole -new --no-sign-in --out-dir <dir> --case-name <name> \
    --patient-first <str> --patient-last <str> \
    [--doctor-first <str>] [--doctor-last <str>] \
    (--upper-scan <mesh|url> | --lower-scan <mesh|url> | both) [--scan-format <ext>]
  SmileInspectorConsole -new (--case-id <cms id> | --case-ids <id,id,...>) [--out-dir <dir>] [--upload-result]
    A case of the CMS that is not NEW is skipped.

Mode 2 - open local case, optional gingiva / teeth folder, optional single-file landmarks & revisions JSON, save:
  SmileInspectorConsole -open --no-sign-in --case <path/to/case.zip> \
    [--upper-gingiva <mesh>] [--lower-gingiva <mesh>] \
    [--teeth <dir>] [--landmarks <landmarks_*.json>] \
    [--revisions <revisions_*.json>] [--update-main-only]
  Optional --update-main-only: perform only main setup recomputation and save:
    open case -> updateMainRevision() -> save. No gingiva/teeth/landmarks/revisions import in this flow.
  The case's default (main) jaw pair exists after case creation; teeth and landmarks always apply to that setup.
  Files in <dir> (non-recursive) whose names contain tooth_<N> (universal 1-32) are loaded in name order.
  Optional --landmarks: one JSON file (tooth keys universal 1-32; 7 points with numeric x,y,z), after teeth.
    If the path is missing or not a file, only a warning is logged and the case continues without landmarks.
  Optional --revisions: one JSON file (Revision_NN blocks). If you pass --revisions, the file must exist - otherwise an
    error is reported and the case is not saved. Requires exactly one jaw pair before import; largest NN is the
    number of setups - extra jaw pairs are clones of jaw pair index 0 (after teeth/landmarks on main). Staging is taken
    only from per-tooth `staging.stage_*` (MeshLib XF or A+b on the stage, or the same under `stage.transform`);
    top-level matrix_a / matrix_b and quaternion-only blobs are not used.
    Missing revision block or empty/non-affine staging uses identity Stage_01 for all teeth on that setup.
    Optional root status_block.statuses[] (per-setup strings): main setup = first containing `approved by doctor`, else
    first containing `accepted for performing` (case-insensitive substring); if absent or no match, main is setup 2 when
    there are at least two setups, else setup 1.
  Order: switch to main jaw pair, teeth, optional landmarks JSON, optional staging from revisions JSON.

Mode 3 - reset local case to "new" minimal state (one setup, jaw scans + metadata as after local create; OF default applied):
  SmileInspectorConsole -reset --no-sign-in --case <path/to/case.zip>
  Drops extra jaw pairs, removes teeth/gingiva/trimline/staging/CBCT/skull links on setup 0 (same cleanup as OcclusalFacialSetup reset).
  If the case stores OriginalScan per jaw (technical.NewCase.keepOriginalScansInCase), JawScan meshes are restored from those,
  global facial/occlusal axes cleared, then the same default OF alignment as console `-open` (`setupOcclusalFacial`) runs.
  Otherwise a warning is logged and axes/meshes stay as after cleanup only. Writes the zip in place, or as above.

Mode 4 - export ML pack from an existing case (open only, no modifications, no save):
  SmileInspectorConsole -save --no-sign-in (--case <path/to/case.zip> | --cases-root <dir>) --export-folder </path/to/folder> \
    (or --case-id <cms id> | --case-ids <id,id,...>, signed in, instead of or beside them)
    [--revisions <revisions_*.json>] [--main-revision] [--ml-basis] \
    [--no-meshes] [--no-clouds] [--no-bases] [--no-xfs] [--export-in-final] [--no-staging] [--staging-only]
  Several cases - --cases-root, every *.zip of <dir> (not its subfolders) in name order, and --case-ids - are
    exported one by one, closing each case before the next; a case with no FinalPos signal is skipped, a case that
    fails does not stop the others, and the run fails if any did; --revisions, one file for one case, is refused
    with them. --ml-basis normalises each case into the ML-model
    basis (preXf from the ML and occlusal/facial axes of the config, the same for every case), as the live /predict
    request sees it; without it the export stays in the raw data-model frame.
  Opens the case (same load as -open, no gingiva/teeth/save); `--revisions` does not apply staging, only supplies `metadata.json`.
    If you pass `--revisions`, the file must exist (same as mode -open).
  Writes `<export-folder>/<case-stem>/`: `objs/Crown_<U>.obj`, `clouds/Crown_<U>.xyz` (U: 1-9 zero-padded as 01-09), optional `bases.json` and `bases/Basis_<U>.ply` (buccal/occlusal arrow polylines; skipped with `--no-bases`) /
  `revisions/Revision_1.json`..`revisions/Revision_<setupCount>.json` and matching `revisions/Revision_*_quats.json` (quat + translation per tooth, same keys as the Revision JSON)
  by default (`--no-xfs` skips these), or with `--main-revision` only `revisions/Revision_N.json` and `Revision_N_quats.json` for the setup that maximizes teeth with non-identity final XF (ties -> smallest N).
  metadata.json: `MainRevision` is that best 1-based N (see `revisions/Revision_<N>.json` for its XFs); `StatusBlock` from `--revisions` when valid array, else `[]`.
  Does not write anything if no setup has at least one non-identity final tooth XF.
  Optional --export-in-final: additionally `objs/Crown_<U>_final.obj` and/or `clouds/Crown_<U>_final.xyz` (same U formatting) with crowns transformed by the best setup's
  per-tooth final XF (same jaw pair as MainRevision), not per Revision_K file (honors --no-meshes / --no-clouds).
  Also writes `staging-for-revision<N>.json` (N = MainRevision): full per-tooth staging of the main jaw pair
  (`MainRevision`, `StageCount`, `Teeth`: per tooth `Strategy` + per-stage `XF`/`Type`). `--no-staging` skips it;
  `--staging-only` writes only that file (no objs/clouds/bases/revisions/metadata).

Mode 5 - staging collision report (open only, no modifications, no save):
  SmileInspectorConsole -collisions --no-sign-in (--case <path/to/case.zip> | --case-id <cms id>) --export-folder </path/to/folder> \
    [--staging keep|simple-average|simple-max|distalization-half|distalization-third]     [--resolve] [--best-of-both] [--constructive] [--pipeline]     [--cancel-after <sec>] [--ipr-relief] [--resolve-twice] [--jaw upper|lower]
  Writes `<export-folder>/<case-stem or cms id>-collisions.json`: every stage x neighbour-pair interproximal collision
  (criterion `clinical.ValidIPContactLevel`, the same that paints the staging table red), per jaw, plus the final
  position check and a summary. Optional --staging re-applies the Simple strategy at Average or Maximum speed
  before measuring (default: keep the staging stored in the case). The case is never saved, so the re-applied
  staging is not persisted.
  Optional --resolve runs a collision search before measuring, so the report shows what it left behind: the
  resolver alone by default, --best-of-both for all three candidates, --constructive for the stage-by-stage
  planner alone, --pipeline for the planner on its configured share of the budget followed by the resolver.
  Optional --cancel-after measures how long a Cancel press would wait, and --ipr-relief plans the minimal IPR
  for whatever is left and resolves again from the strategy plan; --resolve-twice runs the search once more on
  what the first run left, as a second press of the button would; --jaw confines the search to one jaw, as the
  button works on the jaw on screen. The budgets are configuration, not options:
  -config.clinical.StagingCollisionResolve.MaxExtraStages 10 -config.clinical.StagingCollisionResolve.PlannerStageShare 3

Mode 6 - alveolar discrepancy of cases (open only, no modifications, no save):
  SmileInspectorConsole -alveolar-stats --no-sign-in (--case <path/to/case.zip> | --cases-root <dir>) [--out-file <file.json>] \
    [--all-jaw-pairs]   (or --case-id / --case-ids, signed in, with --out-file)
  Measures each case at its INITIAL stage (diagnosis describes the untreated arch): required and available arch
  length, delta, crowding / spacing and the diagnosis of clinical.AlveolarDiscrepancy.ClassificationLimits, per jaw,
  of the main jaw pair (--all-jaw-pairs: of every one). One json for all cases, `<dir>/alveolar-stats.json` by
  default; a case with no measurable jaw is skipped, a case that fails does not stop the others, the run fails if any
  did.

Mode 7 - import cases into the CMS of the account (signs in, as the application does at its start):
  SmileInspectorConsole -import-cases (--case <path/to/case.zip> | --cases-root <dir>) \
    [--email <email> --refresh-token <token> | --accessToken <token> | --service-token <token>]
  Signs in with the tokens given - with the session saved by the GUI when none is - and applies the configuration of
  the account, then for each case: creates it in the CMS, saves it there with the viewer preview, IN_PROGRESS. A
  locked case is skipped, a case that fails does not stop the others, the run fails if any did; a refused sign-in
  ends the run with code 3. Tokens are flags only, never keys of a task.

Mode 8 - export cases into a folder, the reverse of -import-cases:
  SmileInspectorConsole -export-cases (--case-id <cms id> | --case-ids <id,id,...> | --case <case.zip> | ...) --out-dir <dir>
  Each case is opened and saved into <dir> as case file and viewer preview; nothing is written to the CMS. Scans, CBCT
  and other files the CMS keeps beside the case are not downloaded.

Mode 9 - scenario of workflow, as the application's --run (signs in, takes the configuration of the account):
  SmileInspectorConsole --run fast-forward|matching-service \
    (--upper-scan <mesh|url> | --lower-scan <mesh|url> | both | --case <path/to/case.zip> | --case-id <cms id>) \
    [--stop-after <step>] \
    [--outputDirectory <dir>] [--scan-format <ext>] [--create-cms-case] [--upload-result] \
    [--case-status IN_PROGRESS|DONE] \
    [--patient-first-name <str>] [--patient-last-name <str>] [--case-name <str>] \
    [--email <email> --refresh-token <token> | --accessToken <token> | --service-token <token>]
  or SmileInspectorConsole --task <task.json> whose "scenario" is one of them (keys of DgmlService: scan_upper,
  case_id, stop_after, output_directory, output_status, ...). fast-forward walks the steps of
  technical.Workflow.FastForward.Enabled that run on their own up to stop_after; matching-service stops after
  MatchTeeth and keeps the result in the CMS. --case-id opens the case as Open Case does: a NEW one is made of its
  scans, any other is its saved case, continued from the first step with work - scans beside it are refused.
  A result saved to the CMS is set DONE, or what --case-status (case_status) names: IN_PROGRESS for a case a later
  run goes on with; charge_export decides the charge on its own. No window: every step runs below the plugins.
  Codes: 0 done, 1 failed, 2 wrong arguments, 3 authorization failed.

Optional: --log-level trace|debug|info|warn|error (default warn). info says what a run did, debug says why it
chose what it chose, trace follows every step of a search. Logs go to the console and to MRLog_*.txt under the
system temp Logs/ folder.

Optional: --no-sign-in - any mode or scenario on the local configuration, with no account: nothing signs in, no
token is taken. Without it every run signs in first.

Cases: --case <path/to/case.zip>, --cases-root <dir> (its *.zip), --case-id <cms id> and --case-ids <id,id,...>
(case_id, case_ids: of the CMS, signed in) are the same for every mode and scenario. A saved case of the CMS opens as
Open Case opens it, not locked and nothing written to the CMS unless --lock-case (lock_case) asks; a run whose result
goes to the CMS always locks its case, and a lock the run took is given back when it ends.

Optional: --config-dir <dir>  - directory containing GeneralConfig.json and SmileInspectorConsoleConfig.json
(default: current working directory). Run from the build output folder (bin) where configs are copied.

Every mode is a scenario: -<mode> is --run <mode>, and a mode takes only its own options.
Any mode from a task instead of flags, as the application's --run takes one:
  SmileInspectorConsole --task <task.json> [-config.<path> <value> ...] [--log-level <level>] [--config-dir <dir>]
  "scenario": new | open | reset | save | collisions | alveolar-stats | export-cases | import-cases names the mode; every option
  is a key of the same name in snake_case ("export_folder", "no_meshes", "log_level", ...), but --case-name, which is
  "caseName" as in the CMS; a switch is true or false. Relative paths are taken from the folder of the task. "config"
  is applied under the -config.<path> values of the command line, and "output_status" names the report.json written
  when the run ends.
  Options of the mode given beside --task are an error.

)";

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
            "  [K] kill the run now: a case of the CMS stays locked, no report\n"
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
    int argc, char** argv, const std::filesystem::path& configDir, spdlog::level::level_enum logLevel,
    const Json::Value& taskConfig )
{
    std::vector<std::string> configFiles = { "GeneralConfig.json", "SmileInspectorConsoleConfig.json" };
    if ( !configDir.empty() )
    {
        for ( auto& f : configFiles )
            f = ( configDir / f ).string();
    }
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

    AppConfig::load( true );
}

// Flags of console itself, beside any scenario; keys of the same name in task
struct HostArgs
{
    std::filesystem::path configDir;
    // quiet by default: a batch over eighty cases should not spew, and a hard case is debugged with --log-level
    spdlog::level::level_enum logLevel = spdlog::level::level_enum::warn;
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
        { .flag = "--config-dir",
          .key = "config_dir",
          .path = []( HostArgs& a, const std::filesystem::path& v ) { a.configDir = v; } },
    };
    return options;
}

int sUsageError( const std::string& message )
{
    std::cerr << message << "\n" << cUsage;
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
    bool hostFlagGiven = false;
    for ( int i = 1; i < argc; ++i )
    {
        const std::string a = argv[i];
        if ( a == "-h" || a == "--help" )
        {
            std::cout << cUsage;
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
        hostFlagGiven = true;
    }
    if ( !ConsoleTask::isRunAsked( runArgs ) )
        return sUsageError( "no mode given" );
    // flag of console beside task wins over its key
    const auto readHostTask = [&host, hostFlagGiven]( ConsoleTask::Reader& task, std::vector<std::string>& known )
    {
        HostArgs fromTask = host;
        ConsoleTask::readOptions( task, sHostOptions(), fromTask, known );
        if ( !hostFlagGiven )
            host = fromTask;
    };
    if ( const auto finished = ConsoleTask::finishRunArgs( runArgs, readHostTask ); !finished )
        return sUsageError( finished.error() );

    // loop of main thread before anything is posted to it: setup starts services that do
    ConsoleTask::Loop loop;
    sSetupConsoleEnvironment( argc, argv, host.configDir, host.logLevel, ConsoleTask::runConfig() );
    const auto code = SmileInspectorConsole::runScenario( std::move( runArgs.request ), loop );
#ifdef _WIN32
    sTellEndUnderQuestion( code );
#endif
    return static_cast<int>( code );
}
