#include "MlExportMode.h"

#include "CaseConsoleOps.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/ml/FinalPosMlExport.h"

#include "DataModel/MlBasis.h"

namespace
{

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

// Every *.zip of the folder, in name order; counts go to the report
SmileInspectorConsole::RunResult sExportCasesForMl(
    SmileInspectorConsole::Args& args, const Ml::ExportForMlOptions& options )
{
    const auto listed = SmileInspectorConsole::zipCases( args.casesRoot );
    if ( !listed )
        return SmileInspectorConsole::failure( listed.error() );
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
        return { ConsoleTask::ExitCode::Failure, fmt::format( "{} of {} cases failed", failed, cases.size() ) };
    return {};
}

} // namespace

namespace SmileInspectorConsole
{

RunResult exportForMl( Args& args )
{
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
            return failure(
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
        return failure( r.error() );
    if ( *r == Ml::ExportOutcome::NoFinalPosSignal )
        return failure( "exportForML: no setup has any tooth with a non-identity final transform; nothing to write." );
    // export writes into folder of its own, named as case file
    args.report.outputDirectory = args.exportFolder / DataModel::Case::instance().getCaseFileName();
    return {};
}

} // namespace SmileInspectorConsole
