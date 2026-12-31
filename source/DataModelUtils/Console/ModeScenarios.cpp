// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "AlveolarStatsMode.h"
#include "CaseConsoleOps.h"
#include "ConsoleModeArgs.h"
#include "ConsoleScenario.h"
#include "MlExportMode.h"

#include "DataModel/Case.h"
#include "DataModel/JawType.h"

#include "Utils/FatalErrors.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

// Modes of console as scenarios: case files or cases of CMS opened by run, config; each takes only its own options

namespace
{

using Done = std::function<void( MR::Expected<void> )>;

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

// Each case of run opened by context, @p work done on it, stored as settings of run say
void sOnCases(
    ConsoleTask::ConsoleScenarioContext& ctx, Done done,
    std::function<MR::Expected<void>( const ConsoleTask::CaseSource& source )> work )
{
    ConsoleTask::workOnCases(
        ctx, {},
        [work = std::move( work )](
            const ConsoleTask::CaseSource& source, const std::function<void( MR::Expected<void> )>& caseDone )
        { caseDone( work( source ) ); },
        std::move( done ) );
}

MR::Expected<void> sCheckNew( const ConsoleTask::ModeArgs&, const ConsoleTask::ConsoleScenarioParams& params )
{
    const auto& cases = params.cases;
    // case of CMS has names in its card
    if ( std::none_of(
             cases.begin(), cases.end(),
             []( const auto& source ) { return source.cmsId.empty() && !source.scans.empty(); } ) )
        return {};
    if ( params.caseName.empty() )
        return sUsage( "Mode -new requires caseName (--case-name) for a case made of scans." );
    if ( params.patientFirstName.empty() || params.patientLastName.empty() )
        return sUsage(
            "Mode -new requires patientFirstName and patientLastName (--patient-first-name, --patient-last-name) for a case made of scans." );
    return ConsoleTask::checkCaseName( params.caseName );
}

// opening makes case: what is left is to store it
void sRunNew( const ConsoleTask::ModeArgs&, ConsoleTask::ConsoleScenarioContext& ctx, Done done )
{
    sOnCases(
        ctx, std::move( done ),
        [&ctx]( const ConsoleTask::CaseSource& source ) -> MR::Expected<void>
        {
            // case of CMS has comment of its card
            if ( source.cmsId.empty() )
                ConsoleTask::setCaseCommentToParentOf( ctx.params().outputDirectory );
            return {};
        } );
}

MR::Expected<void> sCheckOpen( const ConsoleTask::ModeArgs& args, const ConsoleTask::ConsoleScenarioParams& params )
{
    const bool filled =
        args.upperGingiva || args.lowerGingiva || args.teethDir || args.landmarksPath || args.revisionsJsonPath;
    if ( filled && params.manyCases() )
        return sUsage( "Mode -open: gingiva, teeth, landmarks and revisions belong to one case, not to several." );
    return {};
}

MR::Expected<void> sFillOpenedCase( const ConsoleTask::ModeArgs& args )
{
    if ( args.updateMainOnly )
        return ConsoleTask::updateMainRevision();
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
    return {};
}

// Case file filled or reset by @p done gets folder it lies in as comment; other cases keep theirs
MR::Expected<void> sCommentCaseFile( const ConsoleTask::CaseSource& source, const MR::Expected<void>& done )
{
    if ( done && !source.file.empty() )
        ConsoleTask::setCaseCommentToParentOf( DataModel::Case::instance().getCasePath() );
    return done;
}

void sRunOpen( const ConsoleTask::ModeArgs& args, ConsoleTask::ConsoleScenarioContext& ctx, Done done )
{
    sOnCases(
        ctx, std::move( done ), [&args]( const ConsoleTask::CaseSource& source )
        { return sCommentCaseFile( source, sFillOpenedCase( args ) ); } );
}

void sRunReset( const ConsoleTask::ModeArgs&, ConsoleTask::ConsoleScenarioContext& ctx, Done done )
{
    sOnCases(
        ctx, std::move( done ), []( const ConsoleTask::CaseSource& source )
        { return sCommentCaseFile( source, ConsoleTask::resetCaseToNewLocalState() ); } );
}

MR::Expected<void> sCheckExportCases( const ConsoleTask::ModeArgs&, const ConsoleTask::ConsoleScenarioParams& params )
{
    if ( params.outputDirectory.empty() )
        return sUsage( "Mode -export-cases requires output_directory (--output-directory) to put the cases into." );
    // case file would be saved over itself
    std::error_code ec;
    bool overSource = std::filesystem::equivalent( params.outputDirectory, params.casesRoot, ec );
    for ( const auto& source : params.cases )
        overSource = overSource ||
            ( !source.file.empty() &&
              std::filesystem::equivalent(
                  params.outputDirectory, std::filesystem::absolute( source.file, ec ).parent_path(), ec ) );
    if ( overSource )
        return sUsage(
            "Mode -export-cases: output_directory (--output-directory) is the folder the case files lie in." );
    return {};
}

// opened case is stored as it is
void sRunExportCases( const ConsoleTask::ModeArgs&, ConsoleTask::ConsoleScenarioContext& ctx, Done done )
{
    sOnCases( ctx, std::move( done ), []( const ConsoleTask::CaseSource& ) { return MR::Expected<void>{}; } );
}

MR::Expected<void> sCheckSave( const ConsoleTask::ModeArgs& args, const ConsoleTask::ConsoleScenarioParams& params )
{
    if ( args.exportFolder.empty() )
        return sUsage( "Mode -save requires --export-folder </path/to/folder>." );
    if ( args.stagingOnly && args.noExportStaging )
        return sUsage( "Mode -save: --staging-only and --no-staging cannot be combined." );
    // statuses of one case would be written into metadata of each
    if ( args.revisionsJsonPath && params.manyCases() )
        return sUsage( "Mode -save: --revisions belongs to one case, not to several." );
    return {};
}

MR::Expected<void> sCheckCollisions( const ConsoleTask::ModeArgs& args, const ConsoleTask::ConsoleScenarioParams& )
{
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

void sRunCollisions( const ConsoleTask::ModeArgs& args, ConsoleTask::ConsoleScenarioContext& ctx, Done done )
{
    sOnCases(
        ctx, std::move( done ),
        [&args]( const ConsoleTask::CaseSource& source )
        {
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
                source.name(), args.exportFolder, *sStagingForCollisions( args.stagingForCollisions ), resolve );
        } );
}

MR::Expected<void> sCheckAlveolarStats(
    const ConsoleTask::ModeArgs& args, const ConsoleTask::ConsoleScenarioParams& params )
{
    const bool anyFile = !params.casesRoot.empty() ||
        std::any_of(
            params.cases.begin(), params.cases.end(), []( const auto& source ) { return !source.file.empty(); } );
    if ( args.outFile.empty() && !anyFile )
        return sUsage( "Mode -alveolar-stats: without a case file there is no folder for the json: give --out-file." );
    return {};
}

// What mode is: its options, settings of run, check of them before any work, its work on main thread
struct ModeSpec
{
    const char* name;
    std::initializer_list<const char*> keys;
    ConsoleTask::RunSettings settings;
    MR::Expected<void> ( *check )( const ConsoleTask::ModeArgs&, const ConsoleTask::ConsoleScenarioParams& ) = nullptr;
    void ( *run )( const ConsoleTask::ModeArgs&, ConsoleTask::ConsoleScenarioContext&, Done );
};

class ModeScenario : public ConsoleTask::ConsoleScenarioWithOptions<ConsoleTask::ModeArgs>
{
public:
    explicit ModeScenario( const ModeSpec& spec )
      : name_( spec.name ), options_( ConsoleTask::modeOptions( spec.keys ) ), settings_( spec.settings ),
        check_( spec.check ), run_( spec.run )
    {}

    std::string name() const override { return name_; }

    ConsoleTask::RunSettings settings() const override { return settings_; }

    const std::vector<ConsoleTask::Option<ConsoleTask::ModeArgs>>& options() const override { return options_; }

    MR::Expected<void> validate( const ConsoleTask::ConsoleScenarioParams& params ) const override
    {
        return check_ ? check_( args_, params ) : MR::Expected<void>{};
    }

    void run( ConsoleTask::ConsoleScenarioContext& ctx ) override
    {
        if ( !args_.exportFolder.empty() )
            ctx.report().markStart( args_.exportFolder );
        run_(
            args_, ctx,
            [this, &ctx]( const MR::Expected<void>& result )
            {
                auto& report = ctx.report();
                const auto& cases = ctx.params().cases;
                if ( report.caseName.empty() )
                    report.caseName = ctx.params().manyCases() ? std::string{} : cases.front().name();
                if ( report.outputDirectory.empty() )
                    report.outputDirectory = args_.exportFolder;
                if ( result )
                    ctx.succeed( {} );
                else
                    ctx.fail( result.error() );
            } );
    }
private:
    std::string name_;
    std::vector<ConsoleTask::Option<ConsoleTask::ModeArgs>> options_;
    ConsoleTask::RunSettings settings_;
    MR::Expected<void> ( *check_ )( const ConsoleTask::ModeArgs&, const ConsoleTask::ConsoleScenarioParams& );
    void ( *run_ )( const ConsoleTask::ModeArgs&, ConsoleTask::ConsoleScenarioContext&, Done );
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
          .keys = {},
          .settings = { .open = OpenStatus::New, .storesCase = true },
          .check = sCheckNew,
          .run = sRunNew } );
}

std::unique_ptr<IConsoleScenario> makeOpenScenario()
{
    return sMake(
        { .name = "open",
          .keys = { "upper_gingiva", "lower_gingiva", "teeth", "landmarks", "revisions", "update_main_only" },
          .settings = { .storesCase = true },
          .check = sCheckOpen,
          .run = sRunOpen } );
}

std::unique_ptr<IConsoleScenario> makeResetScenario()
{
    return sMake( { .name = "reset", .keys = {}, .settings = { .storesCase = true }, .run = sRunReset } );
}

std::unique_ptr<IConsoleScenario> makeExportCasesScenario()
{
    return sMake(
        { .name = "export-cases",
          .keys = {},
          .settings = { .storesCase = true },
          .check = sCheckExportCases,
          .run = sRunExportCases } );
}

std::unique_ptr<IConsoleScenario> makeSaveScenario()
{
    return sMake(
        { .name = "save",
          .keys =
              { "export_folder", "revisions", "main_revision", "ml_basis", "no_meshes", "no_clouds", "no_bases",
                "no_xfs", "export_in_final", "no_staging", "staging_only" },
          .check = sCheckSave,
          .run = exportForMl } );
}

std::unique_ptr<IConsoleScenario> makeCollisionsScenario()
{
    return sMake(
        { .name = "collisions",
          .keys =
              { "export_folder", "staging", "resolve", "best_of_both", "constructive", "pipeline", "cancel_after",
                "ipr_relief", "resolve_twice", "jaw" },
          .check = sCheckCollisions,
          .run = sRunCollisions } );
}

std::unique_ptr<IConsoleScenario> makeAlveolarStatsScenario()
{
    return sMake(
        { .name = "alveolar-stats",
          .keys = { "out_file", "all_jaw_pairs" },
          .check = sCheckAlveolarStats,
          .run = alveolarStats } );
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
