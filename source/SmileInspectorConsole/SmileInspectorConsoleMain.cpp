#include "AlveolarStatsMode.h"
#include "CaseConsoleOps.h"
#include "ConsoleArgs.h"
#include "ImportCasesMode.h"
#include "MlExportMode.h"
#include "RunScenarioMode.h"
#include "SmileInspectorConsoleVersion.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/Console/ConsoleTask.h"
#include "DataModelUtils/Threading.h"

#include "Settings/AppConfig.h"

#include "MRMesh/MRSystem.h"

#include <fmt/ranges.h>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>

namespace
{

constexpr const char* cUsage = R"(SmileInspectorConsole - headless case tooling (no GUI).

Mode 1 - new local case (same pipeline as NewCasePlugin: prepareScans + createCaseFromScans):
  SmileInspectorConsole -new --out-dir <dir> --case-name <name> \
    --patient-first <str> --patient-last <str> \
    [--doctor-first <str>] [--doctor-last <str>] \
    (--upper-scan <mesh> | --lower-scan <mesh> | both)

Mode 2 - open local case, optional gingiva / teeth folder, optional single-file landmarks & revisions JSON, save:
  SmileInspectorConsole -open --case <path/to/case.zip> \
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
  SmileInspectorConsole -reset --case <path/to/case.zip>
  Drops extra jaw pairs, removes teeth/gingiva/trimline/staging/CBCT/skull links on setup 0 (same cleanup as OcclusalFacialSetup reset).
  If the case stores OriginalScan per jaw (technical.NewCase.keepOriginalScansInCase), JawScan meshes are restored from those,
  global facial/occlusal axes cleared, then the same default OF alignment as console `-open` (`setupOcclusalFacial`) runs.
  Otherwise a warning is logged and axes/meshes stay as after cleanup only. Writes the zip in place.

Mode 4 - export ML pack from an existing case (open only, no modifications, no save):
  SmileInspectorConsole -save (--case <path/to/case.zip> | --cases-root <dir>) --export-folder </path/to/folder> \
    [--revisions <revisions_*.json>] [--main-revision] [--ml-basis] \
    [--no-meshes] [--no-clouds] [--no-bases] [--no-xfs] [--export-in-final] [--no-staging] [--staging-only]
  --cases-root exports every *.zip of <dir> (not its subfolders) in name order, closing each case before the next;
    a case with no FinalPos signal is skipped, a case that fails does not stop the others, and the run fails if any
    did; --revisions, one file for one case, is refused with it. --ml-basis normalises each case into the ML-model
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
  SmileInspectorConsole -collisions --case <path/to/case.zip> --export-folder </path/to/folder> \
    [--staging keep|simple-average|simple-max|distalization-half|distalization-third]     [--resolve] [--best-of-both] [--constructive] [--pipeline]     [--cancel-after <sec>] [--ipr-relief] [--resolve-twice] [--jaw upper|lower]
  Writes `<export-folder>/<case-stem>-collisions.json`: every stage x neighbour-pair interproximal collision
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
  SmileInspectorConsole -alveolar-stats (--case <path/to/case.zip> | --cases-root <dir>) [--out-file <file.json>] \
    [--all-jaw-pairs]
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

Mode 8 - scenario of workflow, as the application's --run (signs in, takes the configuration of the account):
  SmileInspectorConsole --run fast-forward|matching-service \
    (--upper-scan <mesh|url> | --lower-scan <mesh|url> | both | --case-id <cms id>) [--stop-after <step>] \
    [--outputDirectory <dir>] [--scan-format <ext>] [--create-cms-case] [--upload-result] \
    [--patient-first-name <str>] [--patient-last-name <str>] [--case-name <str>] \
    [--email <email> --refresh-token <token> | --accessToken <token> | --service-token <token>]
  or SmileInspectorConsole --task <task.json> whose "scenario" is one of them (keys of DgmlService: scan_upper,
  case_id, stop_after, output_directory, output_status, ...). fast-forward walks the steps of
  technical.Workflow.FastForward.Enabled that run on their own up to stop_after; matching-service stops after
  MatchTeeth and keeps the result in the CMS. No window: every step runs below the plugins. Codes: 0 done, 1 failed,
  2 wrong arguments, 3 authorization failed.

Optional: --log-level trace|debug|info|warn|error (default warn). info says what a run did, debug says why it
chose what it chose, trace follows every step of a search. Logs go to the console and to MRLog_*.txt under the
system temp Logs/ folder.

Optional: --config-dir <dir>  - directory containing GeneralConfig.json and SmileInspectorConsoleConfig.json
(default: current working directory). Run from the build output folder (bin) where configs are copied.

Any mode from a task instead of flags, as the application's --run takes one:
  SmileInspectorConsole --task <task.json> [-config.<path> <value> ...]
  "scenario": new | open | reset | save | collisions names the mode; every option is a key of the same name in
  snake_case ("export_folder", "no_meshes", "case_name", ...), a switch is true or false. Relative paths are taken
  from the folder of the task. "config" is applied under the -config.<path> values of the command line, and
  "output_status" names the report.json written when the run ends. Flags given beside --task are an error.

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

void sSetupConsoleEnvironment(
    int argc, char** argv, const std::filesystem::path& configDir, spdlog::level::level_enum logLevel,
    const Json::Value& taskConfig )
{
    // no viewer and no loop of it: this thread is the main one, and a command left for that loop is refused
    Threading::setMainThreadWithoutLoop();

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

// Mode: -flag on command line, "scenario" in task.json
struct ModeName
{
    const char* flag;
    const char* scenario;
    SmileInspectorConsole::Args::Mode mode;
};

constexpr ModeName cModes[] = {
    { "-new", "new", SmileInspectorConsole::Args::Mode::New },
    { "-open", "open", SmileInspectorConsole::Args::Mode::Open },
    { "-reset", "reset", SmileInspectorConsole::Args::Mode::Reset },
    { "-save", "save", SmileInspectorConsole::Args::Mode::Save },
    { "-collisions", "collisions", SmileInspectorConsole::Args::Mode::Collisions },
    { "-alveolar-stats", "alveolar-stats", SmileInspectorConsole::Args::Mode::AlveolarStats },
    { "-import-cases", "import-cases", SmileInspectorConsole::Args::Mode::ImportCases } };

std::string sSetLogLevel( SmileInspectorConsole::Args& args, const std::string& level )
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

const std::vector<ConsoleTask::Option<SmileInspectorConsole::Args>>& sOptions()
{
    static const std::vector<ConsoleTask::Option<SmileInspectorConsole::Args>> options =
        ConsoleTask::withSessionOptions<SmileInspectorConsole::Args>( {
        { .flag = "--resolve", .key = "resolve", .on = &SmileInspectorConsole::Args::resolveCollisions },
        { .flag = "--best-of-both", .key = "best_of_both", .on = &SmileInspectorConsole::Args::bestOfBoth },
        { .flag = "--constructive", .key = "constructive", .on = &SmileInspectorConsole::Args::constructive },
        { .flag = "--pipeline", .key = "pipeline", .on = &SmileInspectorConsole::Args::pipeline },
        { .flag = "--ipr-relief", .key = "ipr_relief", .on = &SmileInspectorConsole::Args::iprRelief },
        { .flag = "--resolve-twice", .key = "resolve_twice", .on = &SmileInspectorConsole::Args::resolveTwice },
        { .flag = "--no-meshes", .key = "no_meshes", .on = &SmileInspectorConsole::Args::noExportMeshes },
        { .flag = "--no-clouds", .key = "no_clouds", .on = &SmileInspectorConsole::Args::noExportClouds },
        { .flag = "--no-bases", .key = "no_bases", .on = &SmileInspectorConsole::Args::noExportBases },
        { .flag = "--no-xfs", .key = "no_xfs", .on = &SmileInspectorConsole::Args::noExportXfs },
        { .flag = "--export-in-final", .key = "export_in_final", .on = &SmileInspectorConsole::Args::exportInFinal },
        { .flag = "--main-revision",
          .key = "main_revision",
          .on = &SmileInspectorConsole::Args::exportMainRevisionOnly },
        { .flag = "--no-staging", .key = "no_staging", .on = &SmileInspectorConsole::Args::noExportStaging },
        { .flag = "--staging-only", .key = "staging_only", .on = &SmileInspectorConsole::Args::stagingOnly },
        { .flag = "--update-main-only", .key = "update_main_only", .on = &SmileInspectorConsole::Args::updateMainOnly },
        { .flag = "--ml-basis", .key = "ml_basis", .on = &SmileInspectorConsole::Args::mlBasis },
        { .flag = "--all-jaw-pairs", .key = "all_jaw_pairs", .on = &SmileInspectorConsole::Args::allJawPairs },
        { .flag = "--jaw",
          .key = "jaw",
          .text =
              []( SmileInspectorConsole::Args& a, const std::string& v )
          {
              a.resolveJaw = v;
              return std::string{};
          } },
        { .flag = "--cancel-after",
          .key = "cancel_after",
          .text =
              []( SmileInspectorConsole::Args& a, const std::string& v )
          {
              a.cancelAfterSeconds = static_cast<float>( std::atof( v.c_str() ) );
              return std::string{};
          } },
        { .flag = "--log-level", .key = "log_level", .text = sSetLogLevel },
        { .flag = "--staging",
          .key = "staging",
          .text =
              []( SmileInspectorConsole::Args& a, const std::string& v )
          {
              a.stagingForCollisions = v;
              return std::string{};
          } },
        { .flag = "--case-name",
          .key = "case_name",
          .text =
              []( SmileInspectorConsole::Args& a, const std::string& v )
          {
              a.caseName = v;
              return std::string{};
          } },
        { .flag = "--patient-first",
          .key = "patient_first",
          .text =
              []( SmileInspectorConsole::Args& a, const std::string& v )
          {
              a.patientFirst = v;
              return std::string{};
          } },
        { .flag = "--patient-last",
          .key = "patient_last",
          .text =
              []( SmileInspectorConsole::Args& a, const std::string& v )
          {
              a.patientLast = v;
              return std::string{};
          } },
        { .flag = "--doctor-first",
          .key = "doctor_first",
          .text =
              []( SmileInspectorConsole::Args& a, const std::string& v )
          {
              a.doctorFirst = v;
              return std::string{};
          } },
        { .flag = "--doctor-last",
          .key = "doctor_last",
          .text =
              []( SmileInspectorConsole::Args& a, const std::string& v )
          {
              a.doctorLast = v;
              return std::string{};
          } },
        { .flag = "--out-dir",
          .key = "out_dir",
          .path = []( SmileInspectorConsole::Args& a, const std::filesystem::path& v ) { a.outDir = v; } },
        { .flag = "--case",
          .key = "case",
          .path = []( SmileInspectorConsole::Args& a, const std::filesystem::path& v ) { a.casePath = v; } },
        { .flag = "--upper-gingiva",
          .key = "upper_gingiva",
          .path = []( SmileInspectorConsole::Args& a, const std::filesystem::path& v ) { a.upperGingiva = v; } },
        { .flag = "--lower-gingiva",
          .key = "lower_gingiva",
          .path = []( SmileInspectorConsole::Args& a, const std::filesystem::path& v ) { a.lowerGingiva = v; } },
        { .flag = "--teeth",
          .key = "teeth",
          .path = []( SmileInspectorConsole::Args& a, const std::filesystem::path& v ) { a.teethDir = v; } },
        { .flag = "--landmarks",
          .key = "landmarks",
          .path = []( SmileInspectorConsole::Args& a, const std::filesystem::path& v ) { a.landmarksPath = v; } },
        { .flag = "--revisions",
          .key = "revisions",
          .path = []( SmileInspectorConsole::Args& a, const std::filesystem::path& v ) { a.revisionsJsonPath = v; } },
        { .flag = "--upper-scan",
          .key = "upper_scan",
          .path = []( SmileInspectorConsole::Args& a, const std::filesystem::path& v ) { a.upperScan = v; } },
        { .flag = "--lower-scan",
          .key = "lower_scan",
          .path = []( SmileInspectorConsole::Args& a, const std::filesystem::path& v ) { a.lowerScan = v; } },
        { .flag = "--config-dir",
          .key = "config_dir",
          .path = []( SmileInspectorConsole::Args& a, const std::filesystem::path& v ) { a.configDir = v; } },
        { .flag = "--cases-root",
          .key = "cases_root",
          .path = []( SmileInspectorConsole::Args& a, const std::filesystem::path& v ) { a.casesRoot = v; } },
        { .flag = "--out-file",
          .key = "out_file",
          .path = []( SmileInspectorConsole::Args& a, const std::filesystem::path& v ) { a.outFile = v; } },
        { .flag = "--export-folder",
          .key = "export_folder",
          .path = []( SmileInspectorConsole::Args& a, const std::filesystem::path& v ) { a.exportFolder = v; } },
    } );
    return options;
}

// Fills @p args from task.json as the flags would, with config and report of the task
MR::Expected<void> sLoadTask( SmileInspectorConsole::Args& args )
{
    auto loaded = ConsoleTask::Reader::load( args.taskPath );
    if ( !loaded )
        return MR::unexpected( loaded.error() );
    auto& task = *loaded;
    task.path( "output_status", args.report.statusPath );
    std::string scenario;
    task.text( "scenario", scenario );
    const auto mode = std::find_if(
        std::begin( cModes ), std::end( cModes ), [&]( const ModeName& m ) { return scenario == m.scenario; } );
    if ( mode == std::end( cModes ) )
        task.fail(
            ( scenario.empty() ? "no \"scenario\" in the task"
                               : "Unknown scenario '" + scenario + "': this application does not run it" ) +
            fmt::format(
                ". Modes: new, open, reset, save, collisions, alveolar-stats, import-cases; workflow: {}.",
                fmt::join( ConsoleTask::consoleScenarioNames(), ", " ) ) );
    else
        args.mode = mode->mode;
    std::vector<std::string> known = { "scenario", "config", "output_status" };
    ConsoleTask::readOptions( task, sOptions(), args, known );
    Json::Value dropped( Json::arrayValue );
    task.config( task.json(), args.taskConfig, nullptr, dropped );
    if ( const auto r = task.result(); !r )
        return r;
    args.report.task = scenario;
    if ( const auto unknown = ConsoleTask::unknownMembers( task.json(), known ); !unknown.empty() )
        args.report.unknownFields["task"] = unknown;
    return {};
}

SmileInspectorConsole::RunResult sUsageError( const std::string& message )
{
    std::cerr << message << "\n" << cUsage;
    return { ConsoleTask::ExitCode::WrongArguments, message };
}

bool sParseArgs( int argc, char** argv, SmileInspectorConsole::Args& out, std::string& error )
{
    int modesGiven = 0;
    bool optionGiven = false;
    for ( int i = 1; i < argc; ++i )
    {
        const std::string a = argv[i];
        if ( a == "-h" || a == "--help" )
        {
            std::cout << cUsage;
            std::exit( 0 );
        }
        if ( a.starts_with( "-config." ) )
        {
            // a value follows; both are read by setConfigFromCommandLine, this parser only has to step over them
            ++i;
            continue;
        }
        if ( ConsoleTask::matchesFlag( a, "--task" ) )
        {
            auto taskPath = ConsoleTask::takeFlagValue( argc, argv, i, "--task" );
            if ( !taskPath )
            {
                error = taskPath.error();
                return false;
            }
            out.taskPath = PathUtils::stringToPath( *taskPath );
            continue;
        }
        if ( const auto mode = std::find_if(
                 std::begin( cModes ), std::end( cModes ), [&]( const ModeName& m ) { return a == m.flag; } );
             mode != std::end( cModes ) )
        {
            out.mode = mode->mode;
            ++modesGiven;
            continue;
        }
        const auto option = ConsoleTask::takeOption( argc, argv, i, sOptions(), out );
        if ( !option )
        {
            error = option.error();
            return false;
        }
        if ( !*option )
        {
            error = "Unknown argument: " + a;
            return false;
        }
        // tokens cannot be in a task, so they go beside it
        optionGiven = optionGiven || !( *option )->flagOnly;
    }
    if ( !out.taskPath.empty() && ( modesGiven > 0 || optionGiven ) )
    {
        error = "--task carries the parameters of the mode: give them in the file, not as flags.";
        return false;
    }
    if ( modesGiven > 1 )
    {
        error = "Use only one of -new, -open, -reset, -save, -collisions, -alveolar-stats or -import-cases.";
        return false;
    }
    return true;
}

SmileInspectorConsole::RunResult sValidateAndRun( SmileInspectorConsole::Args& args )
{
    if ( args.mode == SmileInspectorConsole::Args::Mode::None )
    {
        std::cerr << cUsage;
        return { ConsoleTask::ExitCode::WrongArguments, "no mode given" };
    }
    if ( args.mode != SmileInspectorConsole::Args::Mode::AlveolarStats &&
         ( !args.outFile.empty() || args.allJawPairs ) )
        return sUsageError( "--out-file and --all-jaw-pairs belong to -alveolar-stats." );
    const auto& session = args.session;
    if ( args.mode != SmileInspectorConsole::Args::Mode::ImportCases &&
         !( session.email.empty() && session.refreshToken.empty() && session.accessToken.empty() &&
            session.serviceToken.empty() ) )
        return sUsageError( "--email and the tokens belong to -import-cases and --run." );
    if ( const auto checked = ConsoleTask::checkSession( session ); !checked )
        return sUsageError( checked.error() );

    if ( args.mode == SmileInspectorConsole::Args::Mode::New )
    {
        if ( args.outDir.empty() || args.caseName.empty() )
            return sUsageError( "Mode -new requires --out-dir and --case-name." );
        if ( args.patientFirst.empty() || args.patientLast.empty() )
            return sUsageError( "Mode -new requires --patient-first and --patient-last." );
        const bool hasUpper = args.upperScan && !args.upperScan->empty();
        const bool hasLower = args.lowerScan && !args.lowerScan->empty();
        if ( !hasUpper && !hasLower )
            return sUsageError(
                "Mode -new requires at least one of --upper-scan or --lower-scan (path to a mesh file)." );

        if ( auto r = SmileInspectorConsole::createNewCaseLocal(
                 args.outDir, args.caseName, args.upperScan, args.lowerScan, args.patientFirst, args.patientLast,
                 args.doctorFirst, args.doctorLast );
             !r )
            return SmileInspectorConsole::failure( r.error() );

        return {};
    }

    if ( args.mode == SmileInspectorConsole::Args::Mode::Open )
    {
        if ( args.casePath.empty() )
            return sUsageError( "Mode -open requires --case <path-to-case.zip>." );
        if ( auto r = SmileInspectorConsole::openCaseSync( args.casePath ); !r )
            return SmileInspectorConsole::failure( r.error() );
        if ( args.updateMainOnly )
        {
            if ( auto r = SmileInspectorConsole::updateMainRevision(); !r )
                return SmileInspectorConsole::failure( r.error() );
            if ( auto r = SmileInspectorConsole::saveOpenedCaseLocally(); !r )
                return SmileInspectorConsole::failure( r.error() );
            return {};
        }

        if ( auto r = SmileInspectorConsole::addGingivaScans( args.upperGingiva, args.lowerGingiva ); !r )
            return SmileInspectorConsole::failure( r.error() );

        SmileInspectorConsole::setupOcclusalFacial();

        SmileInspectorConsole::activateMainJawPairForConsoleOpen();

        if ( auto r = SmileInspectorConsole::addTeethFromDirectory( args.teethDir ); !r )
            return SmileInspectorConsole::failure( r.error() );

        if ( auto r = SmileInspectorConsole::addLandmarksFromPath( args.landmarksPath ); !r )
            return SmileInspectorConsole::failure( r.error() );

        if ( args.revisionsJsonPath )
        {
            if ( auto r = SmileInspectorConsole::addStagingFromRevisionsBundle( *args.revisionsJsonPath ); !r )
                return SmileInspectorConsole::failure( r.error() );
        }

        if ( auto r = SmileInspectorConsole::saveOpenedCaseLocally(); !r )
            return SmileInspectorConsole::failure( r.error() );
        return {};
    }

    if ( args.mode == SmileInspectorConsole::Args::Mode::Reset )
    {
        if ( args.casePath.empty() )
            return sUsageError( "Mode -reset requires --case <path-to-case.zip>." );
        if ( auto r = SmileInspectorConsole::resetCaseToNewLocalState( args.casePath ); !r )
            return SmileInspectorConsole::failure( r.error() );
        return {};
    }

    if ( args.mode == SmileInspectorConsole::Args::Mode::Save )
    {
        if ( args.casePath.empty() == args.casesRoot.empty() )
            return sUsageError( "Mode -save requires one of --case <path-to-case.zip> or --cases-root <dir>." );
        if ( args.exportFolder.empty() )
            return sUsageError( "Mode -save requires --export-folder </path/to/folder>." );
        if ( args.stagingOnly && args.noExportStaging )
            return sUsageError( "Mode -save: --staging-only and --no-staging cannot be combined." );

        // statuses of one case would be written into metadata of each
        if ( args.revisionsJsonPath && !args.casesRoot.empty() )
            return sUsageError( "Mode -save: --revisions belongs to one case, not to --cases-root." );
        return SmileInspectorConsole::exportForMl( args );
    }

    if ( args.mode == SmileInspectorConsole::Args::Mode::Collisions )
    {
        if ( args.casePath.empty() )
            return sUsageError( "Mode -collisions requires --case <path-to-case.zip>." );
        if ( args.exportFolder.empty() )
            return sUsageError( "Mode -collisions requires --export-folder </path/to/folder>." );

        SmileInspectorConsole::StagingForCollisionReport staging =
            SmileInspectorConsole::StagingForCollisionReport::KeepCaseStaging;
        if ( args.stagingForCollisions == "simple-average" )
            staging = SmileInspectorConsole::StagingForCollisionReport::SimpleAverageSpeed;
        else if ( args.stagingForCollisions == "simple-max" )
            staging = SmileInspectorConsole::StagingForCollisionReport::SimpleMaximumSpeed;
        else if ( args.stagingForCollisions == "distalization-half" )
            staging = SmileInspectorConsole::StagingForCollisionReport::DistalizationHalf;
        else if ( args.stagingForCollisions == "distalization-third" )
            staging = SmileInspectorConsole::StagingForCollisionReport::DistalizationThird;
        else if ( args.stagingForCollisions != "keep" )
            return sUsageError(
                "Mode -collisions: --staging must be keep, simple-average, simple-max, "
                "distalization-half or distalization-third." );
        JawType resolveJaw = JawType::Unknown;
        if ( args.resolveJaw == "upper" )
            resolveJaw = JawType::Upper;
        else if ( args.resolveJaw == "lower" )
            resolveJaw = JawType::Lower;
        else if ( !args.resolveJaw.empty() )
            return sUsageError( "Mode -collisions: --jaw must be upper or lower." );

        if ( auto r = SmileInspectorConsole::openCaseSync( args.casePath ); !r )
            return SmileInspectorConsole::failure( r.error() );
        std::optional<SmileInspectorConsole::CollisionResolveOptions> resolve;
        if ( args.resolveCollisions )
        {
            SmileInspectorConsole::CollisionResolveOptions options;
            options.cancelAfterSeconds = args.cancelAfterSeconds;
            options.constructive = args.constructive;
            options.pipeline = args.pipeline;
            options.bestOfBoth = args.bestOfBoth;
            options.iprRelief = args.iprRelief;
            options.again = args.resolveTwice;
            options.jawType = resolveJaw;
            resolve = options;
        }

        if ( auto r = SmileInspectorConsole::writeStagingCollisionReport(
                 args.casePath, args.exportFolder, staging, resolve );
             !r )
            return SmileInspectorConsole::failure( r.error() );
        return {};
    }

    if ( args.mode == SmileInspectorConsole::Args::Mode::AlveolarStats )
    {
        if ( args.casePath.empty() == args.casesRoot.empty() )
            return sUsageError(
                "Mode -alveolar-stats requires one of --case <path-to-case.zip> or --cases-root <dir>." );
        return SmileInspectorConsole::alveolarStats( args );
    }

    if ( args.mode == SmileInspectorConsole::Args::Mode::ImportCases )
    {
        if ( args.casePath.empty() == args.casesRoot.empty() )
            return sUsageError( "Mode -import-cases requires one of --case <path-to-case.zip> or --cases-root <dir>." );
        return SmileInspectorConsole::importCases( args );
    }

    return { ConsoleTask::ExitCode::WrongArguments, "no mode given" };
}

// Whether command line asks for scenario of workflow: --run, or --task whose "scenario" is one
bool sAsksForScenario( const int argc, char** argv )
{
    for ( int i = 1; i < argc; ++i )
    {
        if ( ConsoleTask::matchesFlag( argv[i], "--run" ) )
            return true;
        if ( !ConsoleTask::matchesFlag( argv[i], "--task" ) )
            continue;
        const auto path = ConsoleTask::takeFlagValue( argc, argv, i, "--task" );
        if ( !path )
            return false;
        // task that does not read is told by its mode
        const auto task = ConsoleTask::Reader::load( PathUtils::stringToPath( *path ) );
        const Json::Value& scenario = task ? task->json()["scenario"] : Json::Value::nullSingleton();
        return scenario.isString() && ConsoleTask::findConsoleScenario( scenario.asString() );
    }
    return false;
}

// Scenario of workflow: flags of run, beside them only -config.<path> <value>, --log-level and --config-dir
int sRunScenario( const int argc, char** argv )
{
    ConsoleTask::RunArgs runArgs;
    SmileInspectorConsole::Args args;
    for ( int i = 1; i < argc; ++i )
    {
        const std::string a = argv[i];
        if ( a.starts_with( "-config." ) )
        {
            // value follows; both are read by setConfigFromCommandLine
            ++i;
            continue;
        }
        const auto taken = ConsoleTask::takeRunArg( argc, argv, i, runArgs );
        if ( !taken )
            return static_cast<int>( sUsageError( taken.error() ).code );
        if ( *taken )
            continue;
        if ( ConsoleTask::matchesFlag( a, "--log-level" ) || ConsoleTask::matchesFlag( a, "--config-dir" ) )
        {
            const auto option = ConsoleTask::takeOption( argc, argv, i, sOptions(), args );
            if ( !option )
                return static_cast<int>( sUsageError( option.error() ).code );
            continue;
        }
        return static_cast<int>( sUsageError( "Unknown argument beside a scenario of workflow: " + a ).code );
    }
    if ( const auto finished = ConsoleTask::finishRunArgs( runArgs ); !finished )
    {
        std::cerr << finished.error() << "\n";
        return static_cast<int>( ConsoleTask::ExitCode::WrongArguments );
    }
    sSetupConsoleEnvironment( argc, argv, args.configDir, args.logLevel, ConsoleTask::runConfig() );
    return static_cast<int>( SmileInspectorConsole::runScenario( std::move( runArgs.request ) ) );
}

} // namespace

int main( int argc, char** argv )
{
    Utils::System::setupInitialLocale();
#ifdef _WIN32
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

    SmileInspectorConsole::registerScenarios();
    if ( sAsksForScenario( argc, argv ) )
        return sRunScenario( argc, argv );

    SmileInspectorConsole::Args args;
    std::string parseError;
    if ( !sParseArgs( argc, argv, args, parseError ) )
    {
        std::cerr << parseError << "\n" << cUsage;
        return static_cast<int>( ConsoleTask::ExitCode::WrongArguments );
    }
    if ( !args.taskPath.empty() )
    {
        if ( const auto r = sLoadTask( args ); !r )
        {
            std::cerr << r.error() << "\n";
            args.report.write( false, r.error() );
            return static_cast<int>( ConsoleTask::ExitCode::WrongArguments );
        }
    }

    sSetupConsoleEnvironment( argc, argv, args.configDir, args.logLevel, args.taskConfig );
    if ( !args.report.unknownFields.empty() )
        Logs::warn( "Ignored task fields {}", args.report.unknownFields.toStyledString() );

    const auto result = sValidateAndRun( args );
    args.report.caseName = !args.caseName.empty() ? args.caseName : PathUtils::pathToString( args.casePath.stem() );
    if ( args.report.outputDirectory.empty() )
        args.report.outputDirectory =
            args.mode == SmileInspectorConsole::Args::Mode::New ? args.outDir : args.exportFolder;
    // before teardown, which may crash after good run
    args.report.write( result.code == ConsoleTask::ExitCode::Success, result.message );
    if ( result.abandonWork )
    {
        // as --run ends: nothing waits for the work that hangs, neither the teardown nor the statics
        Logs::flush();
#ifdef _WIN32
        TerminateProcess( GetCurrentProcess(), static_cast<UINT>( result.code ) );
#endif
        std::_Exit( static_cast<int>( result.code ) );
    }
    // Tear down case meshes while LinksMeshesCounter/Case singletons are still alive (as CloseCasePlugin /
    // Viewer::launchShut do), else ~DentalMeshObject may run after static destruction took LinksMeshesCounter.
    CaseManagement::closeCase( true );
    return static_cast<int>( result.code );
}
