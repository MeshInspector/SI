// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "AlveolarStatsMode.h"

#include "CaseConsoleOps.h"

#include "DataModelUtils/CaseManagement.h"

#include "DentalGeometry/AlveolarDiscrepancy.h"

#include "MRMesh/MRSerializer.h"

namespace
{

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
    if ( const auto opened = ConsoleTask::openCaseSync( casePath ); !opened )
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

} // namespace

namespace ConsoleTask
{

// Cases of --case or --cases-root into one json; counts go to the report
MR::Expected<void> alveolarStats( const ModeArgs& args, Report& report )
{
    // a bare file name has no folder to put the json beside: absolute first, its folder then
    std::error_code ec;
    const auto casePath = std::filesystem::absolute( args.casePath, ec );
    const auto sourceFolder =
        !args.casesRoot.empty() ? std::filesystem::absolute( args.casesRoot, ec ) : casePath.parent_path();
    std::vector<std::filesystem::path> cases;
    if ( !args.casesRoot.empty() )
    {
        auto listed = zipCases( sourceFolder );
        if ( !listed )
            return MR::unexpected( listed.error() );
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
            return MR::unexpected( "cannot write " + PathUtils::pathToString( outFile ) + ": " + res.error() );
    }
    if ( const auto res = write(); !res )
        return MR::unexpected( "cannot write " + PathUtils::pathToString( outFile ) + ": " + res.error() );
    Logs::info(
        "Alveolar stats: OK={} SKIP={} FAIL={} (of {}) into {}", ok, skipped, failed, cases.size(),
        PathUtils::pathToString( outFile ) );
    report.fields["cases"]["ok"] = Json::UInt64( ok );
    report.fields["cases"]["skipped"] = Json::UInt64( skipped );
    report.fields["cases"]["failed"] = Json::UInt64( failed );
    report.fields["out_file"] = PathUtils::pathToString( outFile );
    if ( failed > 0 )
        return MR::unexpected( fmt::format( "{} of {} cases failed", failed, cases.size() ) );
    return {};
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
