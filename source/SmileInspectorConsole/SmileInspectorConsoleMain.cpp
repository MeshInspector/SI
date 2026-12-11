#include "CaseConsoleOps.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/ml/FinalPosMlExport.h"
#include "DataModelUtils/Threading.h"

#include "Settings/AppConfig.h"

#include "MRMesh/MRSystem.h"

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
  SmileInspectorConsole -save --case <path/to/case.zip> --export-folder </path/to/folder> \
    [--revisions <revisions_*.json>] [--main-revision] \
    [--no-meshes] [--no-clouds] [--no-bases] [--no-xfs] [--export-in-final] [--no-staging] [--staging-only]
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

Optional: --log-level trace|debug|info|warn|error (default warn). info says what a run did, debug says why it
chose what it chose, trace follows every step of a search. Logs go to the console and to MRLog_*.txt under the
system temp Logs/ folder.

Optional: --config-dir <dir>  - directory containing GeneralConfig.json and SmileInspectorConsoleConfig.json
(default: current working directory). Run from the build output folder (bin) where configs are copied.

)";

static void setupConsoleEnvironment(
    int argc, char** argv, const std::filesystem::path& configDir, spdlog::level::level_enum logLevel )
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
    AppConfig::Files::setConfigFromCommandLine( argc, argv );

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
        Collisions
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

    bool sawNew = false;
    bool sawOpen = false;
    bool sawReset = false;
    bool sawSave = false;
    bool sawCollisions = false;
};

static bool parseArgs( int argc, char** argv, Args& out, std::string& error )
{
    auto takeValue = [&]( int& i, const char* flag ) -> const char*
    {
        if ( i + 1 >= argc )
        {
            error = std::string( "Missing value after " ) + flag;
            return nullptr;
        }
        return argv[++i];
    };

    for ( int i = 1; i < argc; ++i )
    {
        std::string a = argv[i];
        if ( a == "-h" || a == "--help" )
        {
            std::cout << cUsage;
            std::exit( 0 );
        }
        if ( a == "-new" )
        {
            out.sawNew = true;
            out.mode = Args::Mode::New;
            continue;
        }
        if ( a == "-open" )
        {
            out.sawOpen = true;
            out.mode = Args::Mode::Open;
            continue;
        }
        if ( a == "-reset" )
        {
            out.sawReset = true;
            out.mode = Args::Mode::Reset;
            continue;
        }
        if ( a == "-save" )
        {
            out.sawSave = true;
            out.mode = Args::Mode::Save;
            continue;
        }
        if ( a == "-collisions" )
        {
            out.sawCollisions = true;
            out.mode = Args::Mode::Collisions;
            continue;
        }
        if ( a == "--resolve" )
        {
            out.resolveCollisions = true;
            continue;
        }
        if ( a == "--best-of-both" )
        {
            out.bestOfBoth = true;
            continue;
        }
        if ( a == "--constructive" )
        {
            out.constructive = true;
            continue;
        }
        if ( a == "--pipeline" )
        {
            out.pipeline = true;
            continue;
        }
        if ( a == "--ipr-relief" )
        {
            out.iprRelief = true;
            continue;
        }
        if ( a == "--resolve-twice" )
        {
            out.resolveTwice = true;
            continue;
        }
        if ( a == "--jaw" )
        {
            if ( const char* v = takeValue( i, "--jaw" ) )
                out.resolveJaw = v;
            else
                return false;
            continue;
        }
        if ( a == "--cancel-after" )
        {
            if ( const char* v = takeValue( i, "--cancel-after" ) )
                out.cancelAfterSeconds = static_cast<float>( std::atof( v ) );
            else
                return false;
            continue;
        }
        if ( a == "--log-level" )
        {
            const char* v = takeValue( i, "--log-level" );
            if ( !v )
                return false;
            const std::string level = v;
            if ( level == "trace" )
                out.logLevel = spdlog::level::level_enum::trace;
            else if ( level == "debug" )
                out.logLevel = spdlog::level::level_enum::debug;
            else if ( level == "info" )
                out.logLevel = spdlog::level::level_enum::info;
            else if ( level == "warn" )
                out.logLevel = spdlog::level::level_enum::warn;
            else if ( level == "error" )
                out.logLevel = spdlog::level::level_enum::err;
            else
            {
                error = "Unknown --log-level '" + level + "'. Use trace, debug, info, warn or error.";
                return false;
            }
            continue;
        }
        if ( a == "--staging" )
        {
            if ( const char* v = takeValue( i, "--staging" ) )
                out.stagingForCollisions = v;
            else
                return false;
            continue;
        }
        if ( a == "--out-dir" )
        {
            if ( const char* v = takeValue( i, "--out-dir" ) )
                out.outDir = v;
            else
                return false;
            continue;
        }
        if ( a == "--case-name" )
        {
            if ( const char* v = takeValue( i, "--case-name" ) )
                out.caseName = v;
            else
                return false;
            continue;
        }
        if ( a == "--case" )
        {
            if ( const char* v = takeValue( i, "--case" ) )
                out.casePath = v;
            else
                return false;
            continue;
        }
        if ( a == "--upper-gingiva" )
        {
            if ( const char* v = takeValue( i, "--upper-gingiva" ) )
                out.upperGingiva = std::filesystem::path{ v };
            else
                return false;
            continue;
        }
        if ( a == "--lower-gingiva" )
        {
            if ( const char* v = takeValue( i, "--lower-gingiva" ) )
                out.lowerGingiva = std::filesystem::path{ v };
            else
                return false;
            continue;
        }
        if ( a == "--teeth" )
        {
            if ( const char* v = takeValue( i, "--teeth" ) )
                out.teethDir = std::filesystem::path{ v };
            else
                return false;
            continue;
        }
        if ( a == "--landmarks" )
        {
            if ( const char* v = takeValue( i, "--landmarks" ) )
                out.landmarksPath = std::filesystem::path{ v };
            else
                return false;
            continue;
        }
        if ( a == "--revisions" )
        {
            if ( const char* v = takeValue( i, "--revisions" ) )
                out.revisionsJsonPath = std::filesystem::path{ v };
            else
                return false;
            continue;
        }
        if ( a == "--upper-scan" )
        {
            if ( const char* v = takeValue( i, "--upper-scan" ) )
                out.upperScan = std::filesystem::path{ v };
            else
                return false;
            continue;
        }
        if ( a == "--lower-scan" )
        {
            if ( const char* v = takeValue( i, "--lower-scan" ) )
                out.lowerScan = std::filesystem::path{ v };
            else
                return false;
            continue;
        }
        if ( a == "--patient-first" )
        {
            if ( const char* v = takeValue( i, "--patient-first" ) )
                out.patientFirst = v;
            else
                return false;
            continue;
        }
        if ( a == "--patient-last" )
        {
            if ( const char* v = takeValue( i, "--patient-last" ) )
                out.patientLast = v;
            else
                return false;
            continue;
        }
        if ( a == "--doctor-first" )
        {
            if ( const char* v = takeValue( i, "--doctor-first" ) )
                out.doctorFirst = v;
            else
                return false;
            continue;
        }
        if ( a == "--doctor-last" )
        {
            if ( const char* v = takeValue( i, "--doctor-last" ) )
                out.doctorLast = v;
            else
                return false;
            continue;
        }
        if ( a == "--config-dir" )
        {
            if ( const char* v = takeValue( i, "--config-dir" ) )
                out.configDir = v;
            else
                return false;
            continue;
        }
        if ( a == "--export-folder" )
        {
            if ( const char* v = takeValue( i, "--export-folder" ) )
                out.exportFolder = v;
            else
                return false;
            continue;
        }
        if ( a == "--no-meshes" )
        {
            out.noExportMeshes = true;
            continue;
        }
        if ( a == "--no-clouds" )
        {
            out.noExportClouds = true;
            continue;
        }
        if ( a == "--no-bases" )
        {
            out.noExportBases = true;
            continue;
        }
        if ( a == "--no-xfs" )
        {
            out.noExportXfs = true;
            continue;
        }
        if ( a == "--export-in-final" )
        {
            out.exportInFinal = true;
            continue;
        }
        if ( a == "--main-revision" )
        {
            out.exportMainRevisionOnly = true;
            continue;
        }
        if ( a == "--no-staging" )
        {
            out.noExportStaging = true;
            continue;
        }
        if ( a == "--staging-only" )
        {
            out.stagingOnly = true;
            continue;
        }
        if ( a == "--update-main-only" )
        {
            out.updateMainOnly = true;
            continue;
        }
        if ( a.starts_with( "-config." ) )
        {
            // a value follows; both are read by setConfigFromCommandLine, this parser only has to step over them
            ++i;
            continue;
        }
        error = "Unknown argument: " + a;
        return false;
    }
    const int modeFlags = static_cast<int>( out.sawNew ) + static_cast<int>( out.sawOpen ) +
        static_cast<int>( out.sawReset ) + static_cast<int>( out.sawSave ) + static_cast<int>( out.sawCollisions );
    if ( modeFlags > 1 )
    {
        error = "Use only one of -new, -open, -reset, -save, or -collisions.";
        return false;
    }
    return true;
}

static int validateAndRun( Args& args )
{
    if ( args.mode == Args::Mode::None )
    {
        std::cerr << cUsage;
        return 2;
    }

    if ( args.mode == Args::Mode::New )
    {
        if ( args.outDir.empty() || args.caseName.empty() )
        {
            std::cerr << "Mode -new requires --out-dir and --case-name.\n" << cUsage;
            return 2;
        }
        if ( args.patientFirst.empty() || args.patientLast.empty() )
        {
            std::cerr << "Mode -new requires --patient-first and --patient-last.\n" << cUsage;
            return 2;
        }
        const bool hasUpper = args.upperScan && !args.upperScan->empty();
        const bool hasLower = args.lowerScan && !args.lowerScan->empty();
        if ( !hasUpper && !hasLower )
        {
            std::cerr << "Mode -new requires at least one of --upper-scan or --lower-scan (path to a mesh file).\n"
                      << cUsage;
            return 2;
        }

        if ( auto r = SmileInspectorConsole::createNewCaseLocal(
                 args.outDir, args.caseName, args.upperScan, args.lowerScan, args.patientFirst, args.patientLast,
                 args.doctorFirst, args.doctorLast );
             !r )
        {
            Logs::error( "{}", r.error() );
            return 1;
        }

        return 0;
    }

    if ( args.mode == Args::Mode::Open )
    {
        if ( args.casePath.empty() )
        {
            std::cerr << "Mode -open requires --case <path-to-case.zip>.\n" << cUsage;
            return 2;
        }
        if ( auto r = SmileInspectorConsole::openCaseSync( args.casePath ); !r )
        {
            Logs::error( "{}", r.error() );
            return 1;
        }
        if ( args.updateMainOnly )
        {
            if ( auto r = SmileInspectorConsole::updateMainRevision(); !r )
            {
                Logs::error( "{}", r.error() );
                return 1;
            }
            if ( auto r = SmileInspectorConsole::saveOpenedCaseLocally(); !r )
            {
                Logs::error( "{}", r.error() );
                return 1;
            }
            return 0;
        }

        if ( auto r = SmileInspectorConsole::addGingivaScans( args.upperGingiva, args.lowerGingiva ); !r )
        {
            Logs::error( "{}", r.error() );
            return 1;
        }

        SmileInspectorConsole::setupOcclusalFacial();

        SmileInspectorConsole::activateMainJawPairForConsoleOpen();

        if ( auto r = SmileInspectorConsole::addTeethFromDirectory( args.teethDir ); !r )
        {
            Logs::error( "{}", r.error() );
            return 1;
        }

        if ( auto r = SmileInspectorConsole::addLandmarksFromPath( args.landmarksPath ); !r )
        {
            Logs::error( "{}", r.error() );
            return 1;
        }

        if ( args.revisionsJsonPath )
        {
            if ( auto r = SmileInspectorConsole::addStagingFromRevisionsBundle( *args.revisionsJsonPath ); !r )
            {
                Logs::error( "{}", r.error() );
                return 1;
            }
        }

        if ( auto r = SmileInspectorConsole::saveOpenedCaseLocally(); !r )
        {
            Logs::error( "{}", r.error() );
            return 1;
        }
        return 0;
    }

    if ( args.mode == Args::Mode::Reset )
    {
        if ( args.casePath.empty() )
        {
            std::cerr << "Mode -reset requires --case <path-to-case.zip>.\n" << cUsage;
            return 2;
        }
        if ( auto r = SmileInspectorConsole::resetCaseToNewLocalState( args.casePath ); !r )
        {
            Logs::error( "{}", r.error() );
            return 1;
        }
        return 0;
    }

    if ( args.mode == Args::Mode::Save )
    {
        if ( args.casePath.empty() )
        {
            std::cerr << "Mode -save requires --case <path-to-case.zip>.\n" << cUsage;
            return 2;
        }
        if ( args.exportFolder.empty() )
        {
            std::cerr << "Mode -save requires --export-folder </path/to/folder>.\n" << cUsage;
            return 2;
        }
        if ( args.stagingOnly && args.noExportStaging )
        {
            std::cerr << "Mode -save: --staging-only and --no-staging cannot be combined.\n" << cUsage;
            return 2;
        }
        if ( auto r = SmileInspectorConsole::openCaseSync( args.casePath ); !r )
        {
            Logs::error( "{}", r.error() );
            return 1;
        }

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
            if ( !std::filesystem::is_regular_file( *args.revisionsJsonPath ) )
            {
                Logs::error(
                    "--revisions must be an existing JSON file: {}.", MR::utf8string( *args.revisionsJsonPath ) );
                return 1;
            }
            mlOpt.revisionsJsonForMetadata = *args.revisionsJsonPath;
        }

        if ( auto r = Ml::exportForFinalPosModelLearning( args.exportFolder, mlOpt ); !r )
        {
            Logs::error( "{}", r.error() );
            return 1;
        }
        return 0;
    }

    if ( args.mode == Args::Mode::Collisions )
    {
        if ( args.casePath.empty() )
        {
            std::cerr << "Mode -collisions requires --case <path-to-case.zip>.\n" << cUsage;
            return 2;
        }
        if ( args.exportFolder.empty() )
        {
            std::cerr << "Mode -collisions requires --export-folder </path/to/folder>.\n" << cUsage;
            return 2;
        }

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
        {
            std::cerr << "Mode -collisions: --staging must be keep, simple-average, simple-max, "
                         "distalization-half or distalization-third.\n"
                      << cUsage;
            return 2;
        }
        JawType resolveJaw = JawType::Unknown;
        if ( args.resolveJaw == "upper" )
            resolveJaw = JawType::Upper;
        else if ( args.resolveJaw == "lower" )
            resolveJaw = JawType::Lower;
        else if ( !args.resolveJaw.empty() )
        {
            std::cerr << "Mode -collisions: --jaw must be upper or lower.\n" << cUsage;
            return 2;
        }

        if ( auto r = SmileInspectorConsole::openCaseSync( args.casePath ); !r )
        {
            Logs::error( "{}", r.error() );
            return 1;
        }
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
        {
            Logs::error( "{}", r.error() );
            return 1;
        }
        return 0;
    }

    return 2;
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

    setupConsoleEnvironment( argc, argv, args.configDir, args.logLevel );

    const int exitCode = validateAndRun( args );
    // Tear down case meshes while LinksMeshesCounter/Case singletons are still alive (as CloseCasePlugin /
    // Viewer::launchShut do), else ~DentalMeshObject may run after static destruction took LinksMeshesCounter.
    CaseManagement::closeCase( true );
    return exitCode;
}
