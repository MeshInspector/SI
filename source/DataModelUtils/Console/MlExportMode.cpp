// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "MlExportMode.h"

#include "DataModel/MlBasis.h"

namespace
{

// What export of cases came to; one case given - its failure is error of run, case with nothing to write too
struct MlExport
{
    std::filesystem::path exportFolder;
    bool mlBasis = false;
    Ml::ExportForMlOptions options;
    bool oneCase = false;
    std::filesystem::path outputDirectory;
};

ConsoleTask::CaseResult sExportOpenedCase(
    MlExport& mlExport, const ConsoleTask::CaseSource& source, const MR::Expected<void>& opened )
{
    const auto exported = opened
        ? ConsoleTask::exportOpenCaseForMl( mlExport.exportFolder, mlExport.mlBasis, mlExport.options )
        : MR::Expected<Ml::ExportOutcome>( MR::unexpected( opened.error() ) );
    if ( !exported )
    {
        Logs::error( "Export for ML: FAIL {}: {}", source.name(), exported.error() );
        return { ConsoleTask::CaseOutcome::Failed, exported.error() };
    }
    if ( *exported == Ml::ExportOutcome::NoFinalPosSignal )
    {
        Logs::warn( "Export for ML: SKIP {} (no FinalPos signal)", source.name() );
        return {
            ConsoleTask::CaseOutcome::Skipped,
            "no setup has any tooth with a non-identity final transform; nothing to write" };
    }
    mlExport.outputDirectory = ConsoleTask::mlExportFolderOfOpenCase( mlExport.exportFolder );
    return ConsoleTask::CaseOutcome::Ok;
}

MR::Expected<void> sEndMlExport(
    const MlExport& mlExport, const ConsoleTask::CaseTally& tally, ConsoleTask::Report& report )
{
    if ( mlExport.oneCase )
    {
        if ( tally.ok > 0 )
            report.outputDirectory = mlExport.outputDirectory;
        return ConsoleTask::resultOfCases( tally );
    }
    const size_t total = tally.ok + tally.skipped + tally.failed;
    Logs::info(
        "Export for ML: OK={} SKIP={} FAIL={} (of {}) under {}", tally.ok, tally.skipped, tally.failed, total,
        PathUtils::pathToString( mlExport.exportFolder ) );
    return ConsoleTask::resultOfCases( tally, ConsoleTask::AllSkipped::Succeeds );
}

} // namespace

namespace ConsoleTask
{

MR::Expected<Ml::ExportOutcome> exportOpenCaseForMl(
    const std::filesystem::path& exportFolder, const bool mlBasis, Ml::ExportForMlOptions options )
{
    if ( mlBasis )
    {
        const auto preXf = DataModel::buildCaseToMlBasisXf( DataModel::getMlBasisDirections() );
        if ( !preXf )
            return MR::unexpected( "cannot build ML-model basis transform: " + preXf.error() );
        options.toMlBasisXf = *preXf;
    }
    return Ml::exportForFinalPosModelLearning( exportFolder, options );
}

std::filesystem::path mlExportFolderOfOpenCase( const std::filesystem::path& exportFolder )
{
    return exportFolder / DataModel::Case::instance().getCaseFileName();
}

void exportForMl( const ModeArgs& args, ConsoleScenarioContext& ctx, std::function<void( MR::Expected<void> )> done )
{
    auto mlExport = std::make_shared<MlExport>();
    mlExport->exportFolder = args.exportFolder;
    mlExport->mlBasis = args.mlBasis;
    mlExport->oneCase = !ctx.params().manyCases();
    auto& mlOpt = mlExport->options;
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
            return done(
                MR::unexpected(
                    fmt::format(
                        "--revisions must be an existing JSON file: {}.",
                        PathUtils::pathToString( *args.revisionsJsonPath ) ) ) );
        }
        mlOpt.revisionsJsonForMetadata = *args.revisionsJsonPath;
    }
    runOverCases(
        ctx,
        [mlExport](
            const CaseSource& source, const MR::Expected<void>& opened,
            const std::function<void( CaseResult )> caseDone )
        { caseDone( sExportOpenedCase( *mlExport, source, opened ) ); },
        [&ctx, mlExport, done = std::move( done )]( const CaseTally& tally )
        { done( sEndMlExport( *mlExport, tally, ctx.report() ) ); } );
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
