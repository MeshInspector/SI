#include "CaseConsoleOps.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/ConsoleTask.h"
#include "DataModelUtils/ml/FinalPosMlExport.h"
#include "DataModelUtils/Threading.h"

#include "DentalGeometry/AlveolarDiscrepancy.h"

#include "DataModel/MlBasis.h"
#include "DataModel/StageController.h"

#include "Settings/AppConfig.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRSystem.h"

#include <algorithm>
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

static void setupConsoleEnvironment(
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
    Application::setVersion( "console" );
    Application::createAppFolders();

    // Same as MR::launchDefaultViewer: spdlog to console + rotating file under system temp Logs/ (MRLog_*.txt).
    MR::setupLoggerByDefault();
    Logs::setupConsoleLogLevel( logLevel );

    AppConfig::load( true );
}

struct Args
{
    enum class Mode
    {
        None,
        New,
        Open,
        Reset,
        Save,
        Collisions,
        AlveolarStats
    } mode = Mode::None;

    std::filesystem::path configDir;
    std::filesystem::path outDir;
    std::string caseName;
    std::optional<std::filesystem::path> upperScan;
    std::optional<std::filesystem::path> lowerScan;
    std::filesystem::path casePath;
    std::optional<std::filesystem::path> upperGingiva;
    std::optional<std::filesystem::path> lowerGingiva;
    std::optional<std::filesystem::path> teethDir;
    std::optional<std::filesystem::path> landmarksPath;
    std::optional<std::filesystem::path> revisionsJsonPath;
    std::filesystem::path exportFolder;
    std::filesystem::path casesRoot;
    bool mlBasis = false;
    std::filesystem::path outFile;
    bool allJawPairs = false;

    bool noExportMeshes = false;
    bool noExportClouds = false;
    bool noExportBases = false;
    bool noExportXfs = false;
    bool exportInFinal = false;
    bool exportMainRevisionOnly = false;
    bool noExportStaging = false;
    bool stagingOnly = false;
    bool updateMainOnly = false;
    std::string stagingForCollisions = "keep";
    // quiet by default: a batch over eighty cases should not spew, and a hard case is debugged with --log-level
    spdlog::level::level_enum logLevel = spdlog::level::level_enum::warn;
    bool resolveCollisions = false;
    bool bestOfBoth = false;
    bool constructive = false;
    bool pipeline = false;
    bool iprRelief = false;
    bool resolveTwice = false;
    std::string resolveJaw; // upper, lower, or empty for both
    std::optional<float> cancelAfterSeconds;

    std::string patientFirst;
    std::string patientLast;
    std::string doctorFirst;
    std::string doctorLast;
    std::filesystem::path taskPath;
    Json::Value taskConfig;
    ConsoleTask::Report report;
};

// Mode: -flag on command line, "scenario" in task.json
struct ModeName
{
    const char* flag;
    const char* scenario;
    Args::Mode mode;
};

// Option of the modes: --flag on command line, "key" in task.json. One of the three takes it
struct Option
{
    const char* flag;
    const char* key;
    bool Args::* on = nullptr; // switch: given is on
    // error, empty if taken
    std::string ( *text )( Args&, const std::string& ) = nullptr;
    void ( *path )( Args&, const std::filesystem::path& ) = nullptr;
};

// What validateAndRun ends with: code of process, and why it is not 0
struct RunResult
{
    int code = 0;
    std::string message;
};

constexpr ModeName cModes[] = {
    { "-new", "new", Args::Mode::New },
    { "-open", "open", Args::Mode::Open },
    { "-reset", "reset", Args::Mode::Reset },
    { "-save", "save", Args::Mode::Save },
    { "-collisions", "collisions", Args::Mode::Collisions },
    { "-alveolar-stats", "alveolar-stats", Args::Mode::AlveolarStats } };

std::string sSetLogLevel( Args& args, const std::string& level )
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

const std::vector<Option>& sOptions()
{
    static const std::vector<Option> options = {
        { .flag = "--resolve", .key = "resolve", .on = &Args::resolveCollisions },
        { .flag = "--best-of-both", .key = "best_of_both", .on = &Args::bestOfBoth },
        { .flag = "--constructive", .key = "constructive", .on = &Args::constructive },
        { .flag = "--pipeline", .key = "pipeline", .on = &Args::pipeline },
        { .flag = "--ipr-relief", .key = "ipr_relief", .on = &Args::iprRelief },
        { .flag = "--resolve-twice", .key = "resolve_twice", .on = &Args::resolveTwice },
        { .flag = "--no-meshes", .key = "no_meshes", .on = &Args::noExportMeshes },
        { .flag = "--no-clouds", .key = "no_clouds", .on = &Args::noExportClouds },
        { .flag = "--no-bases", .key = "no_bases", .on = &Args::noExportBases },
        { .flag = "--no-xfs", .key = "no_xfs", .on = &Args::noExportXfs },
        { .flag = "--export-in-final", .key = "export_in_final", .on = &Args::exportInFinal },
        { .flag = "--main-revision", .key = "main_revision", .on = &Args::exportMainRevisionOnly },
        { .flag = "--no-staging", .key = "no_staging", .on = &Args::noExportStaging },
        { .flag = "--staging-only", .key = "staging_only", .on = &Args::stagingOnly },
        { .flag = "--update-main-only", .key = "update_main_only", .on = &Args::updateMainOnly },
        { .flag = "--ml-basis", .key = "ml_basis", .on = &Args::mlBasis },
        { .flag = "--all-jaw-pairs", .key = "all_jaw_pairs", .on = &Args::allJawPairs },
        { .flag = "--jaw",
          .key = "jaw",
          .text =
              []( Args& a, const std::string& v )
          {
              a.resolveJaw = v;
              return std::string{};
          } },
        { .flag = "--cancel-after",
          .key = "cancel_after",
          .text =
              []( Args& a, const std::string& v )
          {
              a.cancelAfterSeconds = static_cast<float>( std::atof( v.c_str() ) );
              return std::string{};
          } },
        { .flag = "--log-level", .key = "log_level", .text = sSetLogLevel },
        { .flag = "--staging",
          .key = "staging",
          .text =
              []( Args& a, const std::string& v )
          {
              a.stagingForCollisions = v;
              return std::string{};
          } },
        { .flag = "--case-name",
          .key = "case_name",
          .text =
              []( Args& a, const std::string& v )
          {
              a.caseName = v;
              return std::string{};
          } },
        { .flag = "--patient-first",
          .key = "patient_first",
          .text =
              []( Args& a, const std::string& v )
          {
              a.patientFirst = v;
              return std::string{};
          } },
        { .flag = "--patient-last",
          .key = "patient_last",
          .text =
              []( Args& a, const std::string& v )
          {
              a.patientLast = v;
              return std::string{};
          } },
        { .flag = "--doctor-first",
          .key = "doctor_first",
          .text =
              []( Args& a, const std::string& v )
          {
              a.doctorFirst = v;
              return std::string{};
          } },
        { .flag = "--doctor-last",
          .key = "doctor_last",
          .text =
              []( Args& a, const std::string& v )
          {
              a.doctorLast = v;
              return std::string{};
          } },
        { .flag = "--out-dir",
          .key = "out_dir",
          .path = []( Args& a, const std::filesystem::path& v ) { a.outDir = v; } },
        { .flag = "--case", .key = "case", .path = []( Args& a, const std::filesystem::path& v ) { a.casePath = v; } },
        { .flag = "--upper-gingiva",
          .key = "upper_gingiva",
          .path = []( Args& a, const std::filesystem::path& v ) { a.upperGingiva = v; } },
        { .flag = "--lower-gingiva",
          .key = "lower_gingiva",
          .path = []( Args& a, const std::filesystem::path& v ) { a.lowerGingiva = v; } },
        { .flag = "--teeth",
          .key = "teeth",
          .path = []( Args& a, const std::filesystem::path& v ) { a.teethDir = v; } },
        { .flag = "--landmarks",
          .key = "landmarks",
          .path = []( Args& a, const std::filesystem::path& v ) { a.landmarksPath = v; } },
        { .flag = "--revisions",
          .key = "revisions",
          .path = []( Args& a, const std::filesystem::path& v ) { a.revisionsJsonPath = v; } },
        { .flag = "--upper-scan",
          .key = "upper_scan",
          .path = []( Args& a, const std::filesystem::path& v ) { a.upperScan = v; } },
        { .flag = "--lower-scan",
          .key = "lower_scan",
          .path = []( Args& a, const std::filesystem::path& v ) { a.lowerScan = v; } },
        { .flag = "--config-dir",
          .key = "config_dir",
          .path = []( Args& a, const std::filesystem::path& v ) { a.configDir = v; } },
        { .flag = "--cases-root",
          .key = "cases_root",
          .path = []( Args& a, const std::filesystem::path& v ) { a.casesRoot = v; } },
        { .flag = "--out-file",
          .key = "out_file",
          .path = []( Args& a, const std::filesystem::path& v ) { a.outFile = v; } },
        { .flag = "--export-folder",
          .key = "export_folder",
          .path = []( Args& a, const std::filesystem::path& v ) { a.exportFolder = v; } },
    };
    return options;
}

// Fills @p args from task.json as the flags would, with config and report of the task
MR::Expected<void> sLoadTask( Args& args )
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
                               : "scenario '" + scenario + "' is not in this application" ) +
            std::string( ": new, open, reset, save, collisions or alveolar-stats" ) );
    else
        args.mode = mode->mode;
    std::vector<std::string> known = { "scenario", "config", "output_status" };
    for ( const Option& option : sOptions() )
    {
        known.push_back( option.key );
        const Json::Value& value = task.json()[option.key];
        if ( value.isNull() )
            continue;
        if ( option.on )
            task.flag( option.key, args.*( option.on ) );
        else if ( option.path )
        {
            std::filesystem::path path;
            task.path( option.key, path );
            option.path( args, path );
        }
        else if ( !value.isString() && !value.isNumeric() )
            task.fail( std::string( "\"" ) + option.key + "\": expected a string" );
        else if ( const auto error = option.text( args, value.asString() ); !error.empty() )
            task.fail( error );
    }
    Json::Value dropped( Json::arrayValue );
    task.config( task.json(), args.taskConfig, nullptr, dropped );
    if ( const auto r = task.result(); !r )
        return r;
    args.report.task = scenario;
    if ( const auto unknown = ConsoleTask::unknownMembers( task.json(), known ); !unknown.empty() )
        args.report.unknownFields["task"] = unknown;
    return {};
}

RunResult sUsageError( const std::string& message )
{
    std::cerr << message << "\n" << cUsage;
    return { 2, message };
}

RunResult sFailure( const std::string& message )
{
    Logs::error( "{}", message );
    return { 1, message };
}

// Opens one case and exports it, in ML-model basis if asked
MR::Expected<Ml::ExportOutcome> sExportCaseForMl(
    const std::filesystem::path& casePath, const std::filesystem::path& exportFolder, const bool mlBasis,
    Ml::ExportForMlOptions options )
{
    if ( auto r = SmileInspectorConsole::openCaseSync( casePath ); !r )
        return MR::unexpected( r.error() );
    if ( mlBasis )
    {
        const auto preXf = DataModel::buildCaseToMlBasisXf( DataModel::getMlBasisDirections() );
        if ( !preXf )
            return MR::unexpected( "cannot build ML-model basis transform: " + preXf.error() );
        options.toMlBasisXf = *preXf;
    }
    return Ml::exportForFinalPosModelLearning( exportFolder, options );
}

// Every *.zip of @p root, not of its subfolders, in name order
MR::Expected<std::vector<std::filesystem::path>> sZipCases( const std::filesystem::path& root )
{
    std::vector<std::filesystem::path> cases;
    std::error_code ec;
    for ( std::filesystem::directory_iterator it( root, ec ); !ec && it != std::filesystem::directory_iterator();
          it.increment( ec ) )
    {
        auto ext = PathUtils::pathToString( it->path().extension() );
        std::transform(
            ext.begin(), ext.end(), ext.begin(), []( unsigned char c ) { return char( std::tolower( c ) ); } );
        // entry whose state cannot be read is no case
        std::error_code entryEc;
        if ( ext == ".zip" && it->is_regular_file( entryEc ) )
            cases.push_back( it->path() );
    }
    if ( ec )
        return MR::unexpected( "cannot read --cases-root " + PathUtils::pathToString( root ) + ": " + ec.message() );
    if ( cases.empty() )
        Logs::warn( "No .zip case files in {}", PathUtils::pathToString( root ) );
    std::sort( cases.begin(), cases.end() );
    return cases;
}

// Every *.zip of the folder, in name order; counts go to the report
RunResult sExportCasesForMl( Args& args, const Ml::ExportForMlOptions& options )
{
    const auto listed = sZipCases( args.casesRoot );
    if ( !listed )
        return sFailure( listed.error() );
    const auto& cases = *listed;

    size_t ok = 0, skipped = 0, failed = 0;
    for ( size_t i = 0; i < cases.size(); ++i )
    {
        const auto name = PathUtils::pathToString( cases[i].filename() );
        Logs::info( "Export for ML: ({}/{}) {}", i + 1, cases.size(), name );
        const auto res = sExportCaseForMl( cases[i], args.exportFolder, args.mlBasis, options );
        CaseManagement::closeCase( true );
        if ( !res )
        {
            ++failed;
            Logs::error( "Export for ML: FAIL {}: {}", name, res.error() );
        }
        else if ( *res == Ml::ExportOutcome::NoFinalPosSignal )
        {
            ++skipped;
            Logs::warn( "Export for ML: SKIP {} (no FinalPos signal)", name );
        }
        else
            ++ok;
    }
    const auto summary = fmt::format(
        "Export for ML: OK={} SKIP={} FAIL={} (of {}) under {}", ok, skipped, failed, cases.size(),
        PathUtils::pathToString( args.exportFolder ) );
    Logs::info( "{}", summary );
    args.report.fields["cases"]["ok"] = Json::UInt64( ok );
    args.report.fields["cases"]["skipped"] = Json::UInt64( skipped );
    args.report.fields["cases"]["failed"] = Json::UInt64( failed );
    if ( failed > 0 )
        return { 1, fmt::format( "{} of {} cases failed", failed, cases.size() ) };
    return {};
}

static bool parseArgs( int argc, char** argv, Args& out, std::string& error )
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
        if ( a == "--task" )
        {
            if ( i + 1 >= argc )
            {
                error = "Missing value after --task";
                return false;
            }
            out.taskPath = argv[++i];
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
        const auto& options = sOptions();
        const auto option =
            std::find_if( options.begin(), options.end(), [&]( const Option& o ) { return a == o.flag; } );
        if ( option == options.end() )
        {
            error = "Unknown argument: " + a;
            return false;
        }
        optionGiven = true;
        if ( option->on )
        {
            out.*( option->on ) = true;
            continue;
        }
        if ( i + 1 >= argc )
        {
            error = std::string( "Missing value after " ) + option->flag;
            return false;
        }
        const char* value = argv[++i];
        if ( option->path )
            option->path( out, std::filesystem::path{ value } );
        else if ( auto err = option->text( out, value ); !err.empty() )
        {
            error = std::move( err );
            return false;
        }
    }
    if ( !out.taskPath.empty() && ( modesGiven > 0 || optionGiven ) )
    {
        error = "--task carries the parameters of the mode: give them in the file, not as flags.";
        return false;
    }
    if ( modesGiven > 1 )
    {
        error = "Use only one of -new, -open, -reset, -save, -collisions or -alveolar-stats.";
        return false;
    }
    return true;
}

const char* sCrowdingSpacingType( const float delta )
{
    if ( delta < 0.f )
        return "crowding";
    if ( delta > 0.f )
        return "spacing";
    return "neutral";
}

// One object per measured jaw of the jaw pair, at its initial stage; number of them
int sAlveolarStatsOfJawPair( Json::Value& jawsJson, const int jawPairIndex, const bool isMain )
{
    const auto jp = DataModel::getJawPair( jawPairIndex );
    if ( !jp )
        return 0;
    // diagnosis describes the starting (untreated) arch, wherever the case was saved
    const int initialStage = DataModel::StageController::instance().getInitial().index;
    int written = 0;
    for ( const auto& [jawType, data] : AlveolarDiscrepancy::calculate( jp, initialStage ) )
    {
        if ( !data.measured )
            continue;
        Json::Value jawJson( Json::objectValue );
        jawJson["jaw"] = toString( jawType );
        jawJson["jawPairIndex"] = jawPairIndex;
        jawJson["revisionName"] = jp->getRevisionName();
        jawJson["isMain"] = isMain;
        jawJson["type"] = sCrowdingSpacingType( data.delta );
        jawJson["diagnosis"] = data.diagnosis;
        jawJson["delta"] = data.delta;
        jawJson["requiredLength"] = data.requiredLength;
        jawJson["availableLength"] = data.availableLength;
        jawJson["teethCount"] = DataModel::getTeeth( jp, jawType ).count();
        jawJson["presentedTeethCount"] = DataModel::getTeethPresented( jp, INT_MAX, jawType ).count();
        jawsJson.append( std::move( jawJson ) );
        ++written;
    }
    return written;
}

// One case into json of the cases; whether it was measured, skipped or failed
std::string sAlveolarStatsOfCase(
    const std::filesystem::path& casePath, const bool allJawPairs, Json::Value& casesJson )
{
    Json::Value caseJson( Json::objectValue );
    caseJson["caseFile"] = PathUtils::pathToString( casePath.filename() );
    std::string status;
    if ( const auto opened = SmileInspectorConsole::openCaseSync( casePath ); !opened )
    {
        status = "failed";
        caseJson["error"] = "open failed: " + opened.error();
    }
    else if ( DataModel::getJawPairCount() < 1 )
    {
        status = "failed";
        caseJson["error"] = "no jaw pairs";
    }
    else
    {
        const int jawPairCount = DataModel::getJawPairCount();
        const int mainIdx = DataModel::Case::instance().getMainJawPairIndex();
        Json::Value jawsJson( Json::arrayValue );
        for ( int idx = 0; idx < jawPairCount; ++idx )
            if ( allJawPairs || idx == mainIdx )
                sAlveolarStatsOfJawPair( jawsJson, idx, idx == mainIdx );
        if ( jawsJson.empty() )
        {
            status = "skipped";
            caseJson["error"] = "no alveolar discrepancy data (no presented teeth?)";
        }
        else
        {
            status = "ok";
            caseJson["jaws"] = std::move( jawsJson );
        }
    }
    CaseManagement::closeCase( true );
    caseJson["status"] = status;
    if ( status == "failed" )
        Logs::error( "Alveolar stats: FAIL {}: {}", PathUtils::pathToString( casePath ), caseJson["error"].asString() );
    else if ( status == "skipped" )
        Logs::warn( "Alveolar stats: SKIP {} (no data)", PathUtils::pathToString( casePath ) );
    casesJson.append( std::move( caseJson ) );
    return status;
}

// Cases of --case or --cases-root into one json; counts go to the report
RunResult sAlveolarStats( Args& args )
{
    // a bare file name has no folder to put the json beside: absolute first, its folder then
    std::error_code ec;
    const auto casePath = std::filesystem::absolute( args.casePath, ec );
    const auto sourceFolder =
        !args.casesRoot.empty() ? std::filesystem::absolute( args.casesRoot, ec ) : casePath.parent_path();
    std::vector<std::filesystem::path> cases;
    if ( !args.casesRoot.empty() )
    {
        auto listed = sZipCases( sourceFolder );
        if ( !listed )
            return sFailure( listed.error() );
        cases = std::move( *listed );
    }
    else
        cases.push_back( casePath );
    const auto outFile = !args.outFile.empty() ? args.outFile : sourceFolder / "alveolar-stats.json";

    Json::Value root( Json::objectValue );
    root["schemaVersion"] = 1;
    root["sourceFolder"] = PathUtils::pathToString( sourceFolder );
    root["jawPairScope"] = args.allJawPairs ? "all" : "main";
    root["cases"] = Json::Value( Json::arrayValue );
    size_t ok = 0, skipped = 0, failed = 0;
    // after each case: a run that hangs or dies keeps cases measured before
    auto write = [&]
    {
        root["summary"]["cases"] = Json::UInt( cases.size() );
        root["summary"]["ok"] = Json::UInt( ok );
        root["summary"]["skipped"] = Json::UInt( skipped );
        root["summary"]["failed"] = Json::UInt( failed );
        return MR::serializeJsonValue( root, outFile );
    };
    for ( size_t i = 0; i < cases.size(); ++i )
    {
        Logs::info( "Alveolar stats: ({}/{}) {}", i + 1, cases.size(), PathUtils::pathToString( cases[i].filename() ) );
        const auto status = sAlveolarStatsOfCase( cases[i], args.allJawPairs, root["cases"] );
        ( status == "ok" ? ok : status == "skipped" ? skipped : failed ) += 1;
        if ( const auto res = write(); !res )
            return sFailure( "cannot write " + PathUtils::pathToString( outFile ) + ": " + res.error() );
    }
    if ( const auto res = write(); !res )
        return sFailure( "cannot write " + PathUtils::pathToString( outFile ) + ": " + res.error() );
    Logs::info(
        "Alveolar stats: OK={} SKIP={} FAIL={} (of {}) into {}", ok, skipped, failed, cases.size(),
        PathUtils::pathToString( outFile ) );
    args.report.fields["cases"]["ok"] = Json::UInt64( ok );
    args.report.fields["cases"]["skipped"] = Json::UInt64( skipped );
    args.report.fields["cases"]["failed"] = Json::UInt64( failed );
    args.report.fields["out_file"] = PathUtils::pathToString( outFile );
    if ( failed > 0 )
        return { 1, fmt::format( "{} of {} cases failed", failed, cases.size() ) };
    return {};
}

static RunResult validateAndRun( Args& args )
{
    if ( args.mode == Args::Mode::None )
    {
        std::cerr << cUsage;
        return { 2, "no mode given" };
    }
    if ( args.mode != Args::Mode::AlveolarStats && ( !args.outFile.empty() || args.allJawPairs ) )
        return sUsageError( "--out-file and --all-jaw-pairs belong to -alveolar-stats." );

    if ( args.mode == Args::Mode::New )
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
            return sFailure( r.error() );

        return {};
    }

    if ( args.mode == Args::Mode::Open )
    {
        if ( args.casePath.empty() )
            return sUsageError( "Mode -open requires --case <path-to-case.zip>." );
        if ( auto r = SmileInspectorConsole::openCaseSync( args.casePath ); !r )
            return sFailure( r.error() );
        if ( args.updateMainOnly )
        {
            if ( auto r = SmileInspectorConsole::updateMainRevision(); !r )
                return sFailure( r.error() );
            if ( auto r = SmileInspectorConsole::saveOpenedCaseLocally(); !r )
                return sFailure( r.error() );
            return {};
        }

        if ( auto r = SmileInspectorConsole::addGingivaScans( args.upperGingiva, args.lowerGingiva ); !r )
            return sFailure( r.error() );

        SmileInspectorConsole::setupOcclusalFacial();

        SmileInspectorConsole::activateMainJawPairForConsoleOpen();

        if ( auto r = SmileInspectorConsole::addTeethFromDirectory( args.teethDir ); !r )
            return sFailure( r.error() );

        if ( auto r = SmileInspectorConsole::addLandmarksFromPath( args.landmarksPath ); !r )
            return sFailure( r.error() );

        if ( args.revisionsJsonPath )
        {
            if ( auto r = SmileInspectorConsole::addStagingFromRevisionsBundle( *args.revisionsJsonPath ); !r )
                return sFailure( r.error() );
        }

        if ( auto r = SmileInspectorConsole::saveOpenedCaseLocally(); !r )
            return sFailure( r.error() );
        return {};
    }

    if ( args.mode == Args::Mode::Reset )
    {
        if ( args.casePath.empty() )
            return sUsageError( "Mode -reset requires --case <path-to-case.zip>." );
        if ( auto r = SmileInspectorConsole::resetCaseToNewLocalState( args.casePath ); !r )
            return sFailure( r.error() );
        return {};
    }

    if ( args.mode == Args::Mode::Save )
    {
        if ( args.casePath.empty() == args.casesRoot.empty() )
            return sUsageError( "Mode -save requires one of --case <path-to-case.zip> or --cases-root <dir>." );
        if ( args.exportFolder.empty() )
            return sUsageError( "Mode -save requires --export-folder </path/to/folder>." );
        if ( args.stagingOnly && args.noExportStaging )
            return sUsageError( "Mode -save: --staging-only and --no-staging cannot be combined." );

        Ml::ExportForMlOptions mlOpt;
        mlOpt.exportMeshes = !args.noExportMeshes;
        mlOpt.exportClouds = !args.noExportClouds;
        mlOpt.exportBases = !args.noExportBases;
        mlOpt.exportFinalXfs = !args.noExportXfs;
        mlOpt.exportCrownsInFinalPose = args.exportInFinal;
        mlOpt.exportMainRevisionOnly = args.exportMainRevisionOnly;
        mlOpt.exportStaging = !args.noExportStaging;
        mlOpt.stagingOnly = args.stagingOnly;
        if ( args.revisionsJsonPath )
        {
            // statuses of one case would be written into metadata of each
            if ( !args.casesRoot.empty() )
                return sUsageError( "Mode -save: --revisions belongs to one case, not to --cases-root." );
            if ( !std::filesystem::is_regular_file( *args.revisionsJsonPath ) )
            {
                return sFailure(
                    fmt::format(
                        "--revisions must be an existing JSON file: {}.",
                        PathUtils::pathToString( *args.revisionsJsonPath ) ) );
            }
            mlOpt.revisionsJsonForMetadata = *args.revisionsJsonPath;
        }

        if ( !args.casesRoot.empty() )
            return sExportCasesForMl( args, mlOpt );
        const auto r = sExportCaseForMl( args.casePath, args.exportFolder, args.mlBasis, mlOpt );
        if ( !r )
            return sFailure( r.error() );
        if ( *r == Ml::ExportOutcome::NoFinalPosSignal )
            return sFailure(
                "exportForML: no setup has any tooth with a non-identity final transform; nothing to write." );
        // export writes into folder of its own, named as case file
        args.report.outputDirectory = args.exportFolder / DataModel::Case::instance().getCaseFileName();
        return {};
    }

    if ( args.mode == Args::Mode::Collisions )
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
            return sFailure( r.error() );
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
            return sFailure( r.error() );
        return {};
    }

    if ( args.mode == Args::Mode::AlveolarStats )
    {
        if ( args.casePath.empty() == args.casesRoot.empty() )
            return sUsageError(
                "Mode -alveolar-stats requires one of --case <path-to-case.zip> or --cases-root <dir>." );
        return sAlveolarStats( args );
    }

    return { 2, "no mode given" };
}

} // namespace

int main( int argc, char** argv )
{
    Utils::System::setupInitialLocale();

    Args args;
    std::string parseError;
    if ( !parseArgs( argc, argv, args, parseError ) )
    {
        std::cerr << parseError << "\n" << cUsage;
        return 2;
    }
    if ( !args.taskPath.empty() )
    {
        if ( const auto r = sLoadTask( args ); !r )
        {
            std::cerr << r.error() << "\n";
            args.report.write( false, r.error() );
            return 2;
        }
    }

    setupConsoleEnvironment( argc, argv, args.configDir, args.logLevel, args.taskConfig );
    if ( !args.report.unknownFields.empty() )
        Logs::warn( "Ignored task fields {}", args.report.unknownFields.toStyledString() );

    const auto result = validateAndRun( args );
    args.report.caseName = !args.caseName.empty() ? args.caseName : PathUtils::pathToString( args.casePath.stem() );
    if ( args.report.outputDirectory.empty() )
        args.report.outputDirectory = args.mode == Args::Mode::New ? args.outDir : args.exportFolder;
    // before teardown, which may crash after good run
    args.report.write( result.code == 0, result.message );
    // Tear down case meshes while LinksMeshesCounter/Case singletons are still alive (as CloseCasePlugin /
    // Viewer::launchShut do), else ~DentalMeshObject may run after static destruction took LinksMeshesCounter.
    CaseManagement::closeCase( true );
    return result.code;
}
