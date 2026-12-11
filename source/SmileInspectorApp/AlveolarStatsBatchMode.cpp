#include "AlveolarStatsBatchMode.h"

#include "SmileInspectorCommonPlugins/AlveolarDiscrepancyCalculator.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"

#include "DataModel/Case.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawType.h"
#include "DataModel/StageController.h"

#include "Utils/Logs.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRStringConvert.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewerSignals.h"

#include <json/value.h>

#include <boost/signals2/connection.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <climits>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#ifndef __EMSCRIPTEN__

namespace
{

std::optional<std::filesystem::path> gAlveolarStatsCasesRoot;
std::optional<std::filesystem::path> gAlveolarStatsOutFile;
bool gAlveolarStatsAllJawPairs = false;

bool pathEndsWithZip( const std::filesystem::path& p )
{
    const auto ext = p.extension().string();
    if ( ext.size() != 4 )
        return false;
    return ( ext[0] == '.' ) && ( ::tolower( static_cast<unsigned char>( ext[1] ) ) == 'z' ) &&
        ( ::tolower( static_cast<unsigned char>( ext[2] ) ) == 'i' ) &&
        ( ::tolower( static_cast<unsigned char>( ext[3] ) ) == 'p' );
}

void closeOpenedCaseIfAny()
{
    if ( DataModel::isCaseOpened() )
        CaseManagement::closeCase( true );
}

void finishBatchAndStopViewer()
{
    closeOpenedCaseIfAny();
    MR::Viewer::instanceRef().stopEventLoop();
}

// Hard-termination guard for a case whose processing never reports back. Ticks per frame on postDraw; every
// progress step beats it; disarmed on completion.
constexpr int kBatchInactivityTimeoutSec = 300;

class BatchWatchdog
{
public:
    BatchWatchdog() : lastProgress_( std::chrono::steady_clock::now() )
    {
        conn_ = MR::Viewer::instanceRef().signals().postDrawSignal.connect( [this]() { onFrame_(); } );
        MR::Viewer::instanceRef().incrementForceRedrawFrames( 2 );
    }

    void beat() { lastProgress_ = std::chrono::steady_clock::now(); }

    void disarm()
    {
        active_ = false;
        conn_.disconnect();
    }
private:
    void onFrame_()
    {
        if ( !active_ )
            return;
        if ( std::chrono::steady_clock::now() - lastProgress_ <= std::chrono::seconds( kBatchInactivityTimeoutSec ) )
        {
            MR::Viewer::instanceRef().incrementForceRedrawFrames( 2 );
            return;
        }
        active_ = false;
        Logs::error(
            "Alveolar-stats batch: no progress for {} s (stuck async step?); aborting to guarantee termination.",
            kBatchInactivityTimeoutSec );
        finishBatchAndStopViewer();
        conn_.disconnect();
    }

    std::chrono::steady_clock::time_point lastProgress_;
    bool active_ = true;
    boost::signals2::scoped_connection conn_;
};

// delta = availableLength - requiredLength: negative -> teeth don't fit (crowding), positive -> spare room (spacing).
const char* crowdingSpacingType( float delta )
{
    if ( delta < 0.f )
        return "crowding";
    if ( delta > 0.f )
        return "spacing";
    return "neutral";
}

class AlveolarStatsBatchRunner : public std::enable_shared_from_this<AlveolarStatsBatchRunner>
{
public:
    AlveolarStatsBatchRunner(
        std::filesystem::path casesRoot, std::filesystem::path outFile, bool allJawPairs,
        std::shared_ptr<BatchWatchdog> watchdog )
      : casesRoot_( std::move( casesRoot ) ), outFile_( std::move( outFile ) ), allJawPairs_( allJawPairs ),
        watchdog_( std::move( watchdog ) )
    {
        std::error_code iterEc;
        for ( std::filesystem::directory_iterator it( casesRoot_, iterEc );
              !iterEc && it != std::filesystem::directory_iterator(); it.increment( iterEc ) )
        {
            const auto& p = it->path();
            if ( !it->is_regular_file() )
                continue;
            if ( !pathEndsWithZip( p ) )
                continue;
            caseFiles_.push_back( p );
        }
        if ( iterEc )
            Logs::error(
                "Alveolar-stats batch: cannot read directory {}: {}.", MR::utf8string( casesRoot_ ), iterEc.message() );

        std::sort( caseFiles_.begin(), caseFiles_.end() );

        casesJson_ = Json::Value( Json::arrayValue );
    }

    void start()
    {
        if ( caseFiles_.empty() )
        {
            Logs::warn( "Alveolar-stats batch: no .zip case files in {}.", MR::utf8string( casesRoot_ ) );
            writeJson_();
            if ( watchdog_ )
                watchdog_->disarm();
            finishBatchAndStopViewer();
            return;
        }

        Logs::info(
            "Alveolar-stats batch: {} case(s) under {} -> {} ({}).", caseFiles_.size(), MR::utf8string( casesRoot_ ),
            MR::utf8string( outFile_ ), allJawPairs_ ? "all jaw pairs" : "main jaw pair only" );
        openAtIndex( 0 );
    }
private:
    void deferToNextFrame( std::function<void()> fn )
    {
        MR::CommandLoop::appendCommand( std::move( fn ), MR::CommandLoop::StartPosition::AfterWindowAppear );
    }

    void finish_()
    {
        writeJson_();
        Logs::info(
            "Alveolar-stats batch: finished. OK={} SKIP={} FAIL={} (of {}). Output: {}", okCount_, skipCount_,
            failCount_, caseFiles_.size(), MR::utf8string( outFile_ ) );
        if ( watchdog_ )
            watchdog_->disarm();
        finishBatchAndStopViewer();
    }

    void writeJson_()
    {
        Json::Value root( Json::objectValue );
        root["schemaVersion"] = 1;
        root["sourceFolder"] = MR::utf8string( casesRoot_ );
        root["jawPairScope"] = allJawPairs_ ? "all" : "main";

        Json::Value summary( Json::objectValue );
        summary["cases"] = Json::UInt( caseFiles_.size() );
        summary["ok"] = Json::UInt( okCount_ );
        summary["skipped"] = Json::UInt( skipCount_ );
        summary["failed"] = Json::UInt( failCount_ );
        root["summary"] = std::move( summary );

        root["cases"] = casesJson_;

        if ( const auto res = MR::serializeJsonValue( root, outFile_ ); !res )
            Logs::error( "Alveolar-stats batch: cannot write {}: {}.", MR::utf8string( outFile_ ), res.error() );
    }

    void openAtIndex( size_t index )
    {
        if ( index >= caseFiles_.size() )
        {
            finish_();
            return;
        }

        closeOpenedCaseIfAny();

        const auto casePath = caseFiles_[index];
        if ( watchdog_ )
            watchdog_->beat();
        Logs::info(
            "Alveolar-stats batch: opening ({}/{}) {}.", index + 1, caseFiles_.size(), MR::utf8string( casePath ) );

        const auto self = shared_from_this();
        const auto opened = CaseManagement::openCaseSync(
            casePath, DataModel::CaseFileType::Default, /*openCaseLocally=*/true, Threading::MainThread::viewer(),
            /*sendSignal=*/true );
        if ( !opened )
        {
            Logs::error( "Alveolar-stats batch: failed to open {}: {}.", MR::utf8string( casePath ), opened.error() );
            ++failCount_;
            Json::Value caseJson( Json::objectValue );
            caseJson["caseFile"] = MR::utf8string( casePath.filename() );
            caseJson["status"] = "failed";
            caseJson["error"] = "open failed: " + opened.error();
            casesJson_.append( std::move( caseJson ) );
            closeOpenedCaseIfAny();
            deferToNextFrame( [self, next = index + 1]() { self->openAtIndex( next ); } );
            return;
        }
        // Let what CaseOpened set going settle (two frames) before reading teeth/landmarks for the diagnosis.
        deferToNextFrame(
            [self, index, casePath]()
            { self->deferToNextFrame( [self, index, casePath]() { self->onCaseOpened( index, casePath ); } ); } );
    }

    // Reads alveolar discrepancy for the active jaw pair (at its initial stage), appending one object per jaw to
    // `jawsJson`; returns the number of jaws written.
    int readActiveJawPairInto_( Json::Value& jawsJson, int jawPairIndex, bool isMain )
    {
        const auto jp = DataModel::getActiveJawPair();
        if ( !jp )
            return 0;

        // Diagnosis must describe the starting (untreated) arch, so measure at the initial stage.
        auto& stageController = DataModel::StageController::instance();
        if ( const auto res = stageController.switchTo( stageController.getInitial() ); !res )
            Logs::warn(
                "Alveolar-stats batch: cannot switch jaw pair {} to initial stage ({}); measuring current pose.",
                jawPairIndex, res.error() );

        // The calculator recomputes lazily from the active jaw pair's current tooth transforms; flush on demand.
        const auto calc = AlveolarDiscrepancyCalculator::getSharedCalculator();
        calc->processQueuedChanges();

        int written = 0;
        for ( const auto& [jawType, data] : calc->getCalculatedData() )
        {
            if ( !data.measured )
                continue;
            Json::Value jawJson( Json::objectValue );
            jawJson["jaw"] = toString( jawType );
            jawJson["jawPairIndex"] = jawPairIndex;
            jawJson["revisionName"] = jp->getRevisionName();
            jawJson["isMain"] = isMain;
            jawJson["type"] = crowdingSpacingType( data.delta );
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

    void onCaseOpened( size_t index, const std::filesystem::path& casePath )
    {
        if ( watchdog_ )
            watchdog_->beat();

        Json::Value caseJson( Json::objectValue );
        caseJson["caseFile"] = MR::utf8string( casePath.filename() );

        if ( !DataModel::isCaseOpened() || DataModel::getJawPairCount() < 1 )
        {
            Logs::error(
                "Alveolar-stats batch: no opened case / no jaw pairs after success callback: {}.",
                MR::utf8string( casePath ) );
            ++failCount_;
            caseJson["status"] = "failed";
            caseJson["error"] = "no opened case or no jaw pairs";
            casesJson_.append( std::move( caseJson ) );
            deferToNextFrame( [self = shared_from_this(), next = index + 1]() { self->openAtIndex( next ); } );
            return;
        }

        const int jawPairCount = DataModel::getJawPairCount();
        const int mainIdx = DataModel::Case::instance().getMainJawPairIndex();

        std::vector<int> indices;
        if ( allJawPairs_ )
        {
            indices.reserve( jawPairCount );
            for ( int i = 0; i < jawPairCount; ++i )
                indices.push_back( i );
        }
        else if ( mainIdx >= 0 && mainIdx < jawPairCount )
        {
            indices.push_back( mainIdx );
        }

        Json::Value jawsJson( Json::arrayValue );
        for ( const int idx : indices )
        {
            DataModel::switchJawPair( idx );
            readActiveJawPairInto_( jawsJson, idx, idx == mainIdx );
        }

        if ( jawsJson.empty() )
        {
            ++skipCount_;
            caseJson["status"] = "skipped";
            caseJson["error"] = "no alveolar discrepancy data (no presented teeth?)";
            Logs::warn( "Alveolar-stats batch: SKIP {} (no data).", MR::utf8string( casePath ) );
        }
        else
        {
            ++okCount_;
            caseJson["status"] = "ok";
            caseJson["jaws"] = std::move( jawsJson );
            Logs::info( "Alveolar-stats batch: OK {}.", MR::utf8string( casePath ) );
        }
        casesJson_.append( std::move( caseJson ) );

        closeOpenedCaseIfAny();
        deferToNextFrame( [self = shared_from_this(), next = index + 1]() { self->openAtIndex( next ); } );
    }

    std::filesystem::path casesRoot_;
    std::filesystem::path outFile_;
    bool allJawPairs_ = false;
    std::shared_ptr<BatchWatchdog> watchdog_;
    std::vector<std::filesystem::path> caseFiles_;
    Json::Value casesJson_;
    size_t okCount_ = 0;
    size_t skipCount_ = 0;
    size_t failCount_ = 0;
};

/// Same readiness gate as the other batch modes: wait for the web preload overlay and GL.
void tryStartAlveolarStatsBatchWhenReady_( std::filesystem::path root, std::filesystem::path outFile, bool allJawPairs )
{
    if ( !Application::isInitialized() )
    {
        MR::CommandLoop::appendCommand(
            [root = std::move( root ), outFile = std::move( outFile ), allJawPairs]() mutable
            { tryStartAlveolarStatsBatchWhenReady_( std::move( root ), std::move( outFile ), allJawPairs ); },
            MR::CommandLoop::StartPosition::AfterWindowAppear );
        return;
    }
    auto& viewer = MR::Viewer::instanceRef();
    if ( !viewer.isGLInitialized() )
    {
        MR::CommandLoop::appendCommand(
            [root = std::move( root ), outFile = std::move( outFile ), allJawPairs]() mutable
            { tryStartAlveolarStatsBatchWhenReady_( std::move( root ), std::move( outFile ), allJawPairs ); },
            MR::CommandLoop::StartPosition::AfterWindowAppear );
        return;
    }

    auto watchdog = std::make_shared<BatchWatchdog>();
    auto runner = std::make_shared<AlveolarStatsBatchRunner>(
        std::move( root ), std::move( outFile ), allJawPairs, std::move( watchdog ) );
    runner->start();
}

} // namespace

#endif // !__EMSCRIPTEN__

namespace SmileInspectorApp
{

bool consumeAlveolarStatsBatchArgs( int& argc, char** argv, std::string& err )
{
    err.clear();
#ifndef __EMSCRIPTEN__
    gAlveolarStatsCasesRoot.reset();
    gAlveolarStatsOutFile.reset();
    gAlveolarStatsAllJawPairs = false;

    int out = 1;
    for ( int i = 1; i < argc; ++i )
    {
        if ( std::strcmp( argv[i], "--alveolar-stats" ) == 0 )
        {
            if ( i + 1 >= argc )
            {
                err = "Missing directory path after --alveolar-stats.";
                return false;
            }
            std::filesystem::path dir( argv[i + 1] );
            std::error_code ec;
            if ( !std::filesystem::is_directory( dir, ec ) )
            {
                err = "Alveolar-stats batch: path is not a directory: " + std::string( argv[i + 1] );
                return false;
            }
            std::error_code canonEc;
            std::filesystem::path resolved = std::filesystem::weakly_canonical( dir, canonEc );
            if ( canonEc )
                resolved = std::filesystem::absolute( dir );
            gAlveolarStatsCasesRoot = resolved;
            ++i;
            continue;
        }
        if ( std::strcmp( argv[i], "--out" ) == 0 )
        {
            if ( i + 1 >= argc )
            {
                err = "Missing file path after --out.";
                return false;
            }
            gAlveolarStatsOutFile = std::filesystem::path( argv[i + 1] );
            ++i;
            continue;
        }
        if ( std::strcmp( argv[i], "--all-jaw-pairs" ) == 0 )
        {
            gAlveolarStatsAllJawPairs = true;
            continue;
        }
        argv[out++] = argv[i];
    }
    argc = out;

    // --out / --all-jaw-pairs only make sense for an alveolar-stats run; fail fast instead of silently ignoring them.
    if ( ( gAlveolarStatsOutFile || gAlveolarStatsAllJawPairs ) && !gAlveolarStatsCasesRoot )
    {
        err = "--out / --all-jaw-pairs are only valid together with --alveolar-stats <dir>.";
        return false;
    }
#endif
    return true;
}

bool hasAlveolarStatsBatchRequest()
{
#ifndef __EMSCRIPTEN__
    return gAlveolarStatsCasesRoot.has_value();
#else
    return false;
#endif
}

void scheduleAlveolarStatsBatchIfNeeded()
{
#ifndef __EMSCRIPTEN__
    if ( !gAlveolarStatsCasesRoot )
        return;
    const std::filesystem::path root = *gAlveolarStatsCasesRoot;
    const std::filesystem::path outFile =
        gAlveolarStatsOutFile ? *gAlveolarStatsOutFile : ( root / "alveolar-stats.json" );
    const bool allJawPairs = gAlveolarStatsAllJawPairs;
    gAlveolarStatsCasesRoot.reset();
    gAlveolarStatsOutFile.reset();
    gAlveolarStatsAllJawPairs = false;

    MR::CommandLoop::appendCommand(
        [root, outFile, allJawPairs]() { tryStartAlveolarStatsBatchWhenReady_( root, outFile, allJawPairs ); },
        MR::CommandLoop::StartPosition::AfterWindowAppear );
#endif
}

} // namespace SmileInspectorApp
