// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "AlveolarStatsMode.h"
#include "CaseConsoleOps.h"
#include "ConsoleModeArgs.h"
#include "ConsoleScenario.h"
#include "MlExportMode.h"

#include "DataModel/JawType.h"

#include "Utils/FatalErrors.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

// Modes of console as scenarios: local case files and config, no account; each takes only its own options

namespace
{

// Every option of modes; a mode picks its own by key
const std::vector<ConsoleTask::Option<ConsoleTask::ModeArgs>>& sAllOptions()
{
    static const std::vector<ConsoleTask::Option<ConsoleTask::ModeArgs>> options = {
        { .flag = "--resolve", .key = "resolve", .on = &ConsoleTask::ModeArgs::resolveCollisions },
        { .flag = "--best-of-both", .key = "best_of_both", .on = &ConsoleTask::ModeArgs::bestOfBoth },
        { .flag = "--constructive", .key = "constructive", .on = &ConsoleTask::ModeArgs::constructive },
        { .flag = "--pipeline", .key = "pipeline", .on = &ConsoleTask::ModeArgs::pipeline },
        { .flag = "--ipr-relief", .key = "ipr_relief", .on = &ConsoleTask::ModeArgs::iprRelief },
        { .flag = "--resolve-twice", .key = "resolve_twice", .on = &ConsoleTask::ModeArgs::resolveTwice },
        { .flag = "--no-meshes", .key = "no_meshes", .on = &ConsoleTask::ModeArgs::noExportMeshes },
        { .flag = "--no-clouds", .key = "no_clouds", .on = &ConsoleTask::ModeArgs::noExportClouds },
        { .flag = "--no-bases", .key = "no_bases", .on = &ConsoleTask::ModeArgs::noExportBases },
        { .flag = "--no-xfs", .key = "no_xfs", .on = &ConsoleTask::ModeArgs::noExportXfs },
        { .flag = "--export-in-final", .key = "export_in_final", .on = &ConsoleTask::ModeArgs::exportInFinal },
        { .flag = "--main-revision", .key = "main_revision", .on = &ConsoleTask::ModeArgs::exportMainRevisionOnly },
        { .flag = "--no-staging", .key = "no_staging", .on = &ConsoleTask::ModeArgs::noExportStaging },
        { .flag = "--staging-only", .key = "staging_only", .on = &ConsoleTask::ModeArgs::stagingOnly },
        { .flag = "--update-main-only", .key = "update_main_only", .on = &ConsoleTask::ModeArgs::updateMainOnly },
        { .flag = "--ml-basis", .key = "ml_basis", .on = &ConsoleTask::ModeArgs::mlBasis },
        { .flag = "--all-jaw-pairs", .key = "all_jaw_pairs", .on = &ConsoleTask::ModeArgs::allJawPairs },
        { .flag = "--jaw",
          .key = "jaw",
          .text =
              []( ConsoleTask::ModeArgs& a, const std::string& v )
          {
              a.resolveJaw = v;
              return std::string{};
          } },
        { .flag = "--cancel-after",
          .key = "cancel_after",
          .text =
              []( ConsoleTask::ModeArgs& a, const std::string& v )
          {
              a.cancelAfterSeconds = static_cast<float>( std::atof( v.c_str() ) );
              return std::string{};
          } },
        { .flag = "--staging",
          .key = "staging",
          .text =
              []( ConsoleTask::ModeArgs& a, const std::string& v )
          {
              a.stagingForCollisions = v;
              return std::string{};
          } },
        { .flag = "--case-name",
          .key = "case_name",
          .text =
              []( ConsoleTask::ModeArgs& a, const std::string& v )
          {
              a.caseName = v;
              return std::string{};
          } },
        { .flag = "--patient-first",
          .key = "patient_first",
          .text =
              []( ConsoleTask::ModeArgs& a, const std::string& v )
          {
              a.patientFirst = v;
              return std::string{};
          } },
        { .flag = "--patient-last",
          .key = "patient_last",
          .text =
              []( ConsoleTask::ModeArgs& a, const std::string& v )
          {
              a.patientLast = v;
              return std::string{};
          } },
        { .flag = "--doctor-first",
          .key = "doctor_first",
          .text =
              []( ConsoleTask::ModeArgs& a, const std::string& v )
          {
              a.doctorFirst = v;
              return std::string{};
          } },
        { .flag = "--doctor-last",
          .key = "doctor_last",
          .text =
              []( ConsoleTask::ModeArgs& a, const std::string& v )
          {
              a.doctorLast = v;
              return std::string{};
          } },
        { .flag = "--out-dir",
          .key = "out_dir",
          .path = []( ConsoleTask::ModeArgs& a, const std::filesystem::path& v ) { a.outDir = v; } },
        { .flag = "--case",
          .key = "case",
          .path = []( ConsoleTask::ModeArgs& a, const std::filesystem::path& v ) { a.casePath = v; } },
        { .flag = "--upper-gingiva",
          .key = "upper_gingiva",
          .path = []( ConsoleTask::ModeArgs& a, const std::filesystem::path& v ) { a.upperGingiva = v; } },
        { .flag = "--lower-gingiva",
          .key = "lower_gingiva",
          .path = []( ConsoleTask::ModeArgs& a, const std::filesystem::path& v ) { a.lowerGingiva = v; } },
        { .flag = "--teeth",
          .key = "teeth",
          .path = []( ConsoleTask::ModeArgs& a, const std::filesystem::path& v ) { a.teethDir = v; } },
        { .flag = "--landmarks",
          .key = "landmarks",
          .path = []( ConsoleTask::ModeArgs& a, const std::filesystem::path& v ) { a.landmarksPath = v; } },
        { .flag = "--revisions",
          .key = "revisions",
          .path = []( ConsoleTask::ModeArgs& a, const std::filesystem::path& v ) { a.revisionsJsonPath = v; } },
        { .flag = "--upper-scan",
          .key = "upper_scan",
          .path = []( ConsoleTask::ModeArgs& a, const std::filesystem::path& v ) { a.upperScan = v; } },
        { .flag = "--lower-scan",
          .key = "lower_scan",
          .path = []( ConsoleTask::ModeArgs& a, const std::filesystem::path& v ) { a.lowerScan = v; } },
        { .flag = "--cases-root",
          .key = "cases_root",
          .path = []( ConsoleTask::ModeArgs& a, const std::filesystem::path& v ) { a.casesRoot = v; } },
        { .flag = "--out-file",
          .key = "out_file",
          .path = []( ConsoleTask::ModeArgs& a, const std::filesystem::path& v ) { a.outFile = v; } },
        { .flag = "--export-folder",
          .key = "export_folder",
          .path = []( ConsoleTask::ModeArgs& a, const std::filesystem::path& v ) { a.exportFolder = v; } },
    };
    return options;
}

std::optional<ConsoleTask::StagingForCollisionReport> sStagingForCollisions( const std::string& name )
{
    if ( name == "keep" )
        return ConsoleTask::StagingForCollisionReport::KeepCaseStaging;
    if ( name == "simple-average" )
        return ConsoleTask::StagingForCollisionReport::SimpleAverageSpeed;
    if ( name == "simple-max" )
        return ConsoleTask::StagingForCollisionReport::SimpleMaximumSpeed;
    if ( name == "distalization-half" )
        return ConsoleTask::StagingForCollisionReport::DistalizationHalf;
    if ( name == "distalization-third" )
        return ConsoleTask::StagingForCollisionReport::DistalizationThird;
    return std::nullopt;
}

std::optional<JawType> sResolveJaw( const std::string& name )
{
    if ( name.empty() )
        return JawType::Unknown;
    if ( name == "upper" )
        return JawType::Upper;
    if ( name == "lower" )
        return JawType::Lower;
    return std::nullopt;
}

MR::Expected<void> sUsage( const char* message )
{
    return MR::unexpected( std::string( message ) );
}

MR::Expected<void> sCheckNew( const ConsoleTask::ModeArgs& args )
{
    if ( args.outDir.empty() || args.caseName.empty() )
        return sUsage( "Mode -new requires --out-dir and --case-name." );
    if ( args.patientFirst.empty() || args.patientLast.empty() )
        return sUsage( "Mode -new requires --patient-first and --patient-last." );
    const bool hasUpper = args.upperScan && !args.upperScan->empty();
    const bool hasLower = args.lowerScan && !args.lowerScan->empty();
    if ( !hasUpper && !hasLower )
        return sUsage( "Mode -new requires at least one of --upper-scan or --lower-scan (path to a mesh file)." );
    return {};
}

MR::Expected<void> sRunNew( const ConsoleTask::ModeArgs& args, ConsoleTask::Report& )
{
    return ConsoleTask::createNewCaseLocal(
        args.outDir, args.caseName, args.upperScan, args.lowerScan, args.patientFirst, args.patientLast,
        args.doctorFirst, args.doctorLast );
}

MR::Expected<void> sCheckOpen( const ConsoleTask::ModeArgs& args )
{
    if ( args.casePath.empty() )
        return sUsage( "Mode -open requires --case <path-to-case.zip>." );
    return {};
}

MR::Expected<void> sRunOpen( const ConsoleTask::ModeArgs& args, ConsoleTask::Report& )
{
    if ( auto r = ConsoleTask::openCaseSync( args.casePath ); !r )
        return r;
    if ( args.updateMainOnly )
    {
        if ( auto r = ConsoleTask::updateMainRevision(); !r )
            return r;
        return ConsoleTask::saveOpenedCaseLocally();
    }
    if ( auto r = ConsoleTask::addGingivaScans( args.upperGingiva, args.lowerGingiva ); !r )
        return r;
    ConsoleTask::setupOcclusalFacial();
    ConsoleTask::activateMainJawPairForConsoleOpen();
    if ( auto r = ConsoleTask::addTeethFromDirectory( args.teethDir ); !r )
        return r;
    if ( auto r = ConsoleTask::addLandmarksFromPath( args.landmarksPath ); !r )
        return r;
    if ( args.revisionsJsonPath )
        if ( auto r = ConsoleTask::addStagingFromRevisionsBundle( *args.revisionsJsonPath ); !r )
            return r;
    return ConsoleTask::saveOpenedCaseLocally();
}

MR::Expected<void> sCheckReset( const ConsoleTask::ModeArgs& args )
{
    if ( args.casePath.empty() )
        return sUsage( "Mode -reset requires --case <path-to-case.zip>." );
    return {};
}

MR::Expected<void> sRunReset( const ConsoleTask::ModeArgs& args, ConsoleTask::Report& )
{
    return ConsoleTask::resetCaseToNewLocalState( args.casePath );
}

MR::Expected<void> sCheckSave( const ConsoleTask::ModeArgs& args )
{
    if ( args.casePath.empty() == args.casesRoot.empty() )
        return sUsage( "Mode -save requires one of --case <path-to-case.zip> or --cases-root <dir>." );
    if ( args.exportFolder.empty() )
        return sUsage( "Mode -save requires --export-folder </path/to/folder>." );
    if ( args.stagingOnly && args.noExportStaging )
        return sUsage( "Mode -save: --staging-only and --no-staging cannot be combined." );
    // statuses of one case would be written into metadata of each
    if ( args.revisionsJsonPath && !args.casesRoot.empty() )
        return sUsage( "Mode -save: --revisions belongs to one case, not to --cases-root." );
    return {};
}

MR::Expected<void> sCheckCollisions( const ConsoleTask::ModeArgs& args )
{
    if ( args.casePath.empty() )
        return sUsage( "Mode -collisions requires --case <path-to-case.zip>." );
    if ( args.exportFolder.empty() )
        return sUsage( "Mode -collisions requires --export-folder </path/to/folder>." );
    if ( !sStagingForCollisions( args.stagingForCollisions ) )
        return sUsage(
            "Mode -collisions: --staging must be keep, simple-average, simple-max, distalization-half or "
            "distalization-third." );
    if ( !sResolveJaw( args.resolveJaw ) )
        return sUsage( "Mode -collisions: --jaw must be upper or lower." );
    return {};
}

MR::Expected<void> sRunCollisions( const ConsoleTask::ModeArgs& args, ConsoleTask::Report& )
{
    if ( auto r = ConsoleTask::openCaseSync( args.casePath ); !r )
        return r;
    std::optional<ConsoleTask::CollisionResolveOptions> resolve;
    if ( args.resolveCollisions )
        resolve = ConsoleTask::CollisionResolveOptions{
            .cancelAfterSeconds = args.cancelAfterSeconds,
            .constructive = args.constructive,
            .pipeline = args.pipeline,
            .bestOfBoth = args.bestOfBoth,
            .iprRelief = args.iprRelief,
            .again = args.resolveTwice,
            .jawType = *sResolveJaw( args.resolveJaw ) };
    return ConsoleTask::writeStagingCollisionReport(
        args.casePath, args.exportFolder, *sStagingForCollisions( args.stagingForCollisions ), resolve );
}

MR::Expected<void> sCheckAlveolarStats( const ConsoleTask::ModeArgs& args )
{
    if ( args.casePath.empty() == args.casesRoot.empty() )
        return sUsage( "Mode -alveolar-stats requires one of --case <path-to-case.zip> or --cases-root <dir>." );
    return {};
}

// What a mode is: its options, the check of them before any work, its work on the main thread
struct ModeSpec
{
    const char* name;
    std::initializer_list<const char*> keys;
    MR::Expected<void> ( *check )( const ConsoleTask::ModeArgs& );
    MR::Expected<void> ( *run )( const ConsoleTask::ModeArgs&, ConsoleTask::Report& );
    // folder report lists files of when run went well; none - folder of export
    std::filesystem::path ConsoleTask::ModeArgs::* outputDirectory = &ConsoleTask::ModeArgs::exportFolder;
};

class ModeScenario : public ConsoleTask::ConsoleScenarioWithOptions<ConsoleTask::ModeArgs>
{
public:
    explicit ModeScenario( const ModeSpec& spec )
      : name_( spec.name ), options_( ConsoleTask::modeOptions( spec.keys ) ), check_( spec.check ), run_( spec.run ),
        outputDirectory_( spec.outputDirectory )
    {}

    std::string name() const override { return name_; }

    const std::vector<ConsoleTask::Option<ConsoleTask::ModeArgs>>& options() const override { return options_; }

    MR::Expected<void> validate( const ConsoleTask::ConsoleScenarioParams& ) const override { return check_( args_ ); }

    // Work of mode is synchronous, on main thread
    void run( ConsoleTask::ConsoleScenarioContext& ctx ) override
    {
        auto& report = ctx.report();
        const auto result = run_( args_, report );
        if ( report.caseName.empty() )
            report.caseName =
                !args_.caseName.empty() ? args_.caseName : PathUtils::pathToString( args_.casePath.stem() );
        if ( report.outputDirectory.empty() )
            report.outputDirectory = args_.*outputDirectory_;
        if ( result )
            ctx.succeed( {} );
        else
            ctx.fail( result.error() );
    }
private:
    std::string name_;
    std::vector<ConsoleTask::Option<ConsoleTask::ModeArgs>> options_;
    MR::Expected<void> ( *check_ )( const ConsoleTask::ModeArgs& );
    MR::Expected<void> ( *run_ )( const ConsoleTask::ModeArgs&, ConsoleTask::Report& );
    std::filesystem::path ConsoleTask::ModeArgs::* outputDirectory_;
};

std::unique_ptr<ConsoleTask::IConsoleScenario> sMake( const ModeSpec& spec )
{
    return std::make_unique<ModeScenario>( spec );
}

} // namespace

namespace ConsoleTask
{

std::vector<Option<ModeArgs>> modeOptions( const std::initializer_list<const char*> keys )
{
    std::vector<Option<ModeArgs>> options;
    for ( const char* key : keys )
    {
        const auto& all = sAllOptions();
        const auto it = std::find_if(
            all.begin(), all.end(),
            [key]( const ConsoleTask::Option<ConsoleTask::ModeArgs>& o ) { return std::strcmp( o.key, key ) == 0; } );
        if ( it == all.end() )
            MLHelpers::fatalError( std::string( "Console mode: no option " ) + key );
        options.push_back( *it );
    }
    return options;
}

std::unique_ptr<IConsoleScenario> makeNewScenario()
{
    return sMake(
        { .name = "new",
          .keys =
              { "out_dir", "case_name", "patient_first", "patient_last", "doctor_first", "doctor_last", "upper_scan",
                "lower_scan" },
          .check = sCheckNew,
          .run = sRunNew,
          .outputDirectory = &ModeArgs::outDir } );
}

std::unique_ptr<IConsoleScenario> makeOpenScenario()
{
    return sMake(
        { .name = "open",
          .keys = { "case", "upper_gingiva", "lower_gingiva", "teeth", "landmarks", "revisions", "update_main_only" },
          .check = sCheckOpen,
          .run = sRunOpen } );
}

std::unique_ptr<IConsoleScenario> makeResetScenario()
{
    return sMake( { .name = "reset", .keys = { "case" }, .check = sCheckReset, .run = sRunReset } );
}

std::unique_ptr<IConsoleScenario> makeSaveScenario()
{
    return sMake(
        { .name = "save",
          .keys =
              { "case", "cases_root", "export_folder", "revisions", "main_revision", "ml_basis", "no_meshes",
                "no_clouds", "no_bases", "no_xfs", "export_in_final", "no_staging", "staging_only" },
          .check = sCheckSave,
          .run = exportForMl } );
}

std::unique_ptr<IConsoleScenario> makeCollisionsScenario()
{
    return sMake(
        { .name = "collisions",
          .keys =
              { "case", "export_folder", "staging", "resolve", "best_of_both", "constructive", "pipeline",
                "cancel_after", "ipr_relief", "resolve_twice", "jaw" },
          .check = sCheckCollisions,
          .run = sRunCollisions } );
}

std::unique_ptr<IConsoleScenario> makeAlveolarStatsScenario()
{
    return sMake(
        { .name = "alveolar-stats",
          .keys = { "case", "cases_root", "out_file", "all_jaw_pairs" },
          .check = sCheckAlveolarStats,
          .run = alveolarStats } );
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
