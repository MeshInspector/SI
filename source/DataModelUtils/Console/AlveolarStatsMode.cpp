// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "AlveolarStatsMode.h"

#include "DentalGeometry/AlveolarDiscrepancy.h"

#include "MRMesh/MRSerializer.h"

namespace
{

// Json of cases with summary so far
struct AlveolarStats
{
    Json::Value root{ Json::objectValue };
    std::filesystem::path outFile;
    size_t total = 0;
    size_t ok = 0;
    size_t skipped = 0;
    size_t failed = 0;
    // first write that failed: run fails with it
    std::string writeError;

    // after each case: run that hangs or dies keeps cases measured before
    void write()
    {
        root["summary"]["cases"] = Json::UInt( total );
        root["summary"]["ok"] = Json::UInt( ok );
        root["summary"]["skipped"] = Json::UInt( skipped );
        root["summary"]["failed"] = Json::UInt( failed );
        if ( const auto res = MR::serializeJsonValue( root, outFile ); !res && writeError.empty() )
            writeError = "cannot write " + PathUtils::pathToString( outFile ) + ": " + res.error();
    }
};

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

// Opened case into json of cases: measured, skipped or failed
std::string sAlveolarStatsOfCase(
    const ConsoleTask::CaseSource& source, const MR::Expected<void>& opened, const bool allJawPairs,
    Json::Value& casesJson )
{
    Json::Value caseJson( Json::objectValue );
    if ( !source.cmsId.empty() )
        caseJson["case_id"] = source.cmsId;
    else if ( !source.file.empty() )
        caseJson["caseFile"] = PathUtils::pathToString( source.file.filename() );
    else
        caseJson["caseName"] = source.name();
    std::string status;
    if ( !opened )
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
    caseJson["status"] = status;
    if ( status == "failed" )
        Logs::error( "Alveolar stats: FAIL {}: {}", source.name(), caseJson["error"].asString() );
    else if ( status == "skipped" )
        Logs::warn( "Alveolar stats: SKIP {} (no data)", source.name() );
    casesJson.append( std::move( caseJson ) );
    return status;
}

ConsoleTask::CaseResult sMeasureCase(
    AlveolarStats& stats, const ConsoleTask::CaseSource& source, const MR::Expected<void>& opened,
    const bool allJawPairs )
{
    Json::Value& casesJson = stats.root["cases"];
    const auto status = sAlveolarStatsOfCase( source, opened, allJawPairs, casesJson );
    const ConsoleTask::CaseOutcome outcome = status == "ok" ? ConsoleTask::CaseOutcome::Ok
        : status == "skipped"                               ? ConsoleTask::CaseOutcome::Skipped
                                                            : ConsoleTask::CaseOutcome::Failed;
    ++( outcome == ConsoleTask::CaseOutcome::Ok            ? stats.ok
            : outcome == ConsoleTask::CaseOutcome::Skipped ? stats.skipped
                                                           : stats.failed );
    stats.write();
    return { outcome, casesJson[casesJson.size() - 1].get( "error", "" ).asString() };
}

MR::Expected<void> sEndAlveolarStats(
    AlveolarStats& stats, const ConsoleTask::CaseTally& tally, ConsoleTask::Report& report )
{
    stats.write();
    if ( !stats.writeError.empty() )
        return MR::unexpected( stats.writeError );
    Logs::info(
        "Alveolar stats: OK={} SKIP={} FAIL={} (of {}) into {}", tally.ok, tally.skipped, tally.failed, stats.total,
        PathUtils::pathToString( stats.outFile ) );
    report.fields["cases"]["ok"] = Json::UInt64( tally.ok );
    report.fields["cases"]["skipped"] = Json::UInt64( tally.skipped );
    report.fields["cases"]["failed"] = Json::UInt64( tally.failed );
    report.fields["out_file"] = PathUtils::pathToString( stats.outFile );
    if ( tally.failed > 0 )
        return MR::unexpected( fmt::format( "{} of {} cases failed", tally.failed, stats.total ) );
    return {};
}

} // namespace

namespace ConsoleTask
{

// Cases of run into one json; counts go to report
void alveolarStats( const ModeArgs& args, ConsoleScenarioContext& ctx, std::function<void( MR::Expected<void> )> done )
{
    const auto& params = ctx.params();
    // bare file name has no folder for json: absolute first, its folder then
    std::error_code ec;
    std::filesystem::path sourceFolder;
    if ( !params.casesRoot.empty() )
        sourceFolder = std::filesystem::absolute( params.casesRoot, ec );
    else
        for ( const auto& source : params.cases )
            if ( !source.file.empty() )
            {
                sourceFolder = std::filesystem::absolute( source.file, ec ).parent_path();
                break;
            }

    auto stats = std::make_shared<AlveolarStats>();
    stats->outFile = !args.outFile.empty() ? args.outFile : sourceFolder / "alveolar-stats.json";
    stats->total = params.cases.size();
    stats->root["schemaVersion"] = 1;
    stats->root["sourceFolder"] = PathUtils::pathToString( sourceFolder );
    stats->root["jawPairScope"] = args.allJawPairs ? "all" : "main";
    stats->root["cases"] = Json::Value( Json::arrayValue );
    runOverCases(
        ctx,
        [stats, allJawPairs = args.allJawPairs](
            const CaseSource& source, const MR::Expected<void>& opened,
            const std::function<void( CaseResult )> caseDone )
        { caseDone( sMeasureCase( *stats, source, opened, allJawPairs ) ); },
        [&ctx, stats, done = std::move( done )]( const CaseTally& tally )
        { done( sEndAlveolarStats( *stats, tally, ctx.report() ) ); } );
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
