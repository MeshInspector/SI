#include "ScreenshotsBatchMode.h"

#include "SmileInspectorPlugins/FinalPosPlugin.h"

#include "SmileInspectorCommonPlugins/PreviewScreenshots.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"

#include "DataModel/Case.h"
#include "DataModel/DataModelUtils.h"

#include "Utils/Logs.h"

#include "MRMesh/MRStringConvert.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewerSignals.h"
#include "MRViewer/MRViewportGlobalBasis.h"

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

std::optional<std::filesystem::path> gScreenshotsCasesRoot;
// When set (--final-pos-model), recompute AI Final Position with this model before each case's shots.
std::optional<std::string> gScreenshotsFinalPosModelName;

bool pathEndsWithZip( const std::filesystem::path& p )
{
    const auto ext = p.extension().string();
    if ( ext.size() != 4 )
        return false;
    return ( ext[0] == '.' ) && ( ::tolower( static_cast<unsigned char>( ext[1] ) ) == 'z' ) &&
        ( ::tolower( static_cast<unsigned char>( ext[2] ) ) == 'i' ) &&
        ( ::tolower( static_cast<unsigned char>( ext[3] ) ) == 'p' );
}

void activateMainJawPairIfPossible()
{
    if ( !DataModel::isCaseOpened() || DataModel::getJawPairCount() < 1 )
        return;
    const int mainIdx = DataModel::Case::instance().getMainJawPairIndex();
    if ( mainIdx >= 0 && mainIdx < DataModel::getJawPairCount() )
        DataModel::switchJawPair( mainIdx );
}

bool hasPresentedTeethOnMainJawPair()
{
    if ( !DataModel::isCaseOpened() || DataModel::getJawPairCount() < 1 )
        return false;
    const int mainIdx = DataModel::Case::instance().getMainJawPairIndex();
    if ( mainIdx < 0 || mainIdx >= DataModel::getJawPairCount() )
        return false;
    const auto& mainJp = DataModel::getJawPair( mainIdx );
    if ( !mainJp )
        return false;
    return !DataModel::getTeethPresented( mainJp, INT_MAX ).empty();
}

// Preview visibility preset for a headless open: teeth crowns + generated gingiva, scans hidden.
void applyPreviewVisibility( const std::shared_ptr<DataModel::JawPair>& jp )
{
    const auto mask = MR::ViewportMask::all();
    Visibility::setJawScansVisible( false, jp, mask );
    Visibility::setGingivaScansVisible( false, jp, mask );
    Visibility::setOriginalScansVisible( false, jp, mask );
    Visibility::setTeethTreesVisible( true, jp, mask );
    Visibility::setGingivasVisible( true, jp, mask );
}

void hideGlobalBasisOnAllViewports()
{
    auto& viewer = MR::Viewer::instanceRef();
    if ( !viewer.globalBasis )
        return;
    for ( auto& vp : viewer.viewport_list )
        vp.showGlobalBasis( false );
}

void finishBatchAndStopViewer()
{
    if ( DataModel::isCaseOpened() )
        CaseManagement::closeCase( true );
    MR::Viewer::instanceRef().stopEventLoop();
}

// Hard-termination guard for async open/save callbacks that may never fire. Ticks per frame on postDraw;
// every progress step beats it; disarmed on completion.
constexpr int kBatchInactivityTimeoutSec = 300;

class BatchWatchdog
{
public:
    BatchWatchdog() : lastProgress_( std::chrono::steady_clock::now() )
    {
        conn_ = MR::Viewer::instanceRef().signals().postDrawSignal.connect( [this]() { onFrame_(); } );
        // Keep a frame queued so the loop starts drawing (and thus ticking us) immediately.
        MR::Viewer::instanceRef().incrementForceRedrawFrames( 2 );
    }

    void beat() { lastProgress_ = std::chrono::steady_clock::now(); }

    // Normal completion: the runner is stopping the loop itself, so stop watching.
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
            // Keep the loop drawing so we keep ticking while idle; else a hung callback parks it in
            // glfwWaitEvents and the watchdog never fires. Request 2 to stay >0 after draw()'s per-frame decrement.
            MR::Viewer::instanceRef().incrementForceRedrawFrames( 2 );
            return;
        }
        active_ = false;
        Logs::error(
            "Screenshots batch: no progress for {} s (stuck async step?); aborting to guarantee termination.",
            kBatchInactivityTimeoutSec );
        if ( DataModel::isCaseOpened() )
            CaseManagement::closeCase( true );
        MR::Viewer::instanceRef().stopEventLoop();
        conn_.disconnect();
    }

    std::chrono::steady_clock::time_point lastProgress_;
    bool active_ = true;
    boost::signals2::scoped_connection conn_;
};

class ScreenshotsBatchRunner : public std::enable_shared_from_this<ScreenshotsBatchRunner>
{
public:
    // finalPosModelId (non-empty): recompute AI Final Position per case before capture.
    ScreenshotsBatchRunner(
        std::filesystem::path casesRoot, std::string finalPosModelId, std::shared_ptr<BatchWatchdog> watchdog )
      : casesRoot_( std::move( casesRoot ) ), outDir_( casesRoot_ / "screenshots" ),
        finalPosModelId_( std::move( finalPosModelId ) ), watchdog_( std::move( watchdog ) )
    {
        std::error_code ec;
        std::filesystem::create_directories( outDir_, ec );
        if ( ec )
            Logs::error(
                "Screenshots batch: cannot create output directory {}: {}.", MR::utf8string( outDir_ ), ec.message() );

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
                "Screenshots batch: cannot read directory {}: {}.", MR::utf8string( casesRoot_ ), iterEc.message() );

        std::sort( caseFiles_.begin(), caseFiles_.end() );
    }

    void start()
    {
        if ( caseFiles_.empty() )
        {
            Logs::warn( "Screenshots batch: no .zip case files in {}.", MR::utf8string( casesRoot_ ) );
            finish_();
            return;
        }
        Logs::info(
            "Screenshots batch: {} case(s) under {} (PreviewScreenshots config{}).", caseFiles_.size(),
            MR::utf8string( casesRoot_ ), finalPosModelId_.empty() ? "" : ", AI Final Position recompute per case" );
        openAtIndex( 0 );
    }
private:
    void deferToNextFrame( std::function<void()> fn )
    {
        MR::CommandLoop::appendCommand( std::move( fn ), MR::CommandLoop::StartPosition::AfterWindowAppear );
    }

    void finish_()
    {
        if ( watchdog_ )
            watchdog_->disarm();
        finishBatchAndStopViewer();
    }

    void openAtIndex( size_t index )
    {
        if ( index >= caseFiles_.size() )
        {
            Logs::info( "Screenshots batch: finished." );
            finish_();
            return;
        }

        if ( watchdog_ )
            watchdog_->beat();

        if ( DataModel::isCaseOpened() )
        {
            Logs::warn( "Screenshots batch: case already open before loading entry {}; closing first.", index + 1 );
            CaseManagement::closeCase( true );
        }

        const std::filesystem::path casePath = caseFiles_[index];
        Logs::info(
            "Screenshots batch: opening ({}/{}) {}.", index + 1, caseFiles_.size(), MR::utf8string( casePath ) );

        const auto self = shared_from_this();
        const auto opened = CaseManagement::openCaseSync(
            casePath, DataModel::CaseFileType::Default, /*openCaseLocally=*/true, Threading::MainThread::viewer(),
            /*sendSignal=*/true );
        if ( !opened )
        {
            Logs::error( "Screenshots batch: failed to open {}: {}.", MR::utf8string( casePath ), opened.error() );
            if ( DataModel::isCaseOpened() )
                CaseManagement::closeCase( true );
            deferToNextFrame( [self, next = index + 1]() { self->openAtIndex( next ); } );
            return;
        }
        // Defer twice so CaseOpened handlers and render prep settle before capture.
        deferToNextFrame(
            [self, index, casePath]()
            { self->deferToNextFrame( [self, index, casePath]() { self->onCaseOpened( index, casePath ); } ); } );
    }

    void advanceToNext_( size_t index )
    {
        if ( DataModel::isCaseOpened() )
            CaseManagement::closeCase( true );
        deferToNextFrame( [self = shared_from_this(), next = index + 1]() { self->openAtIndex( next ); } );
    }

    void onCaseOpened( size_t index, const std::filesystem::path& casePath )
    {
        if ( watchdog_ )
            watchdog_->beat();

        if ( !DataModel::isCaseOpened() )
        {
            Logs::error(
                "Screenshots batch: success callback without open case; skipping {}.", MR::utf8string( casePath ) );
            deferToNextFrame( [self = shared_from_this(), next = index + 1]() { self->openAtIndex( next ); } );
            return;
        }

        if ( !MR::Viewer::instanceRef().isGLInitialized() )
        {
            Logs::error( "Screenshots batch: OpenGL not ready; skipping {}.", MR::utf8string( casePath ) );
            advanceToNext_( index );
            return;
        }

        activateMainJawPairIfPossible();

        // No model requested, or no teeth to predict: capture directly without AI Final Position.
        if ( finalPosModelId_.empty() || !hasPresentedTeethOnMainJawPair() )
        {
            captureAndAdvance_( index, casePath );
            return;
        }

        auto* finalPos = FinalPosPlugin::instance();
        if ( !finalPos )
        {
            Logs::error(
                "Screenshots batch: Final Position plugin unavailable; cannot run --final-pos-model for {}; skipping.",
                MR::utf8string( casePath ) );
            advanceToNext_( index );
            return;
        }

        Logs::info(
            "Screenshots batch: running AI Final Position (model id '{}') for {}.", finalPosModelId_,
            MR::utf8string( casePath ) );
        finalPos->runAiFinalPositionPredictionHeadless(
            finalPosModelId_,
            [self = shared_from_this(), index, casePath]()
            {
                // Let the applied final transforms settle one frame before capturing.
                self->deferToNextFrame( [self, index, casePath]() { self->captureAndAdvance_( index, casePath ); } );
            },
            [self = shared_from_this(), index, casePath]( const std::string& err )
            {
                Logs::error(
                    "Screenshots batch: AI Final Position failed for {}: {}; skipping case.",
                    MR::utf8string( casePath ), err );
                self->advanceToNext_( index );
            } );
    }

    // Captures the open case via the shared PreviewScreenshots core, then closes it and queues the next.
    void captureAndAdvance_( size_t index, const std::filesystem::path& casePath )
    {
        if ( watchdog_ )
            watchdog_->beat();

        // Runs deferred, so the case may have been closed meanwhile (e.g. watchdog abort); don't capture a closed case.
        if ( !DataModel::isCaseOpened() )
        {
            Logs::warn(
                "Screenshots batch: case not open at capture time for {}; skipping.", MR::utf8string( casePath ) );
            advanceToNext_( index );
            return;
        }

        // Clean preview look: no global-basis gizmo in the shots.
        hideGlobalBasisOnAllViewports();

        auto opts = PreviewScreenshots::optionsFromConfig();
        opts.applyVisibility = &applyPreviewVisibility;

        // We are already on the GUI thread here (deferred via CommandLoop), so call the core directly.
        const auto files = PreviewScreenshots::captureOnGuiThread( outDir_, opts );
        Logs::info(
            "Screenshots batch: wrote {} screenshot(s) for {}.", files.size(), MR::utf8string( casePath.stem() ) );

        advanceToNext_( index );
    }

    std::filesystem::path casesRoot_;
    std::filesystem::path outDir_;
    std::string finalPosModelId_;
    std::shared_ptr<BatchWatchdog> watchdog_;
    std::vector<std::filesystem::path> caseFiles_;
};

void startScreenshotsRunner_(
    std::filesystem::path root, std::string finalPosModelId, std::shared_ptr<BatchWatchdog> watchdog )
{
    auto runner = std::make_shared<ScreenshotsBatchRunner>(
        std::move( root ), std::move( finalPosModelId ), std::move( watchdog ) );
    runner->start();
}

/// Same readiness as `ImportCasesBatchMode` / `OpenCasePlugin`: wait for web preload overlay to finish and GL.
void tryStartScreenshotsBatchWhenReady_( std::filesystem::path root, std::optional<std::string> finalPosModelName )
{
    if ( !Application::isInitialized() )
    {
        MR::CommandLoop::appendCommand(
            [root = std::move( root ), finalPosModelName = std::move( finalPosModelName )]() mutable
            { tryStartScreenshotsBatchWhenReady_( std::move( root ), std::move( finalPosModelName ) ); },
            MR::CommandLoop::StartPosition::AfterWindowAppear );
        return;
    }
    auto& viewer = MR::Viewer::instanceRef();
    if ( !viewer.isGLInitialized() )
    {
        MR::CommandLoop::appendCommand(
            [root = std::move( root ), finalPosModelName = std::move( finalPosModelName )]() mutable
            { tryStartScreenshotsBatchWhenReady_( std::move( root ), std::move( finalPosModelName ) ); },
            MR::CommandLoop::StartPosition::AfterWindowAppear );
        return;
    }

    // Armed only now (viewer ready) so the preload/GL startup wait isn't counted as inactivity.
    auto watchdog = std::make_shared<BatchWatchdog>();

    if ( !finalPosModelName )
    {
        startScreenshotsRunner_( std::move( root ), /*finalPosModelId=*/std::string{}, watchdog );
        return;
    }

    // --final-pos-model: resolve the model name to an id once, up front; abort the whole batch if it can't be resolved.
    auto* finalPos = FinalPosPlugin::instance();
    if ( !finalPos )
    {
        Logs::error(
            "Screenshots batch: --final-pos-model given but the Final Position plugin is unavailable; no cases processed." );
        watchdog->disarm();
        MR::Viewer::instanceRef().stopEventLoop();
        return;
    }

    const std::string modelName = *finalPosModelName;
    Logs::info( "Screenshots batch: resolving AI Final Position model '{}'...", modelName );
    finalPos->resolveAiModelByName(
        modelName,
        [root = std::move( root ), watchdog]( const std::string& modelId ) mutable
        {
            watchdog->beat();
            Logs::info( "Screenshots batch: AI Final Position model resolved (id '{}').", modelId );
            startScreenshotsRunner_( std::move( root ), modelId, watchdog );
        },
        [watchdog]( const std::string& err )
        {
            Logs::error( "Screenshots batch: {}; no cases processed.", err );
            watchdog->disarm();
            MR::Viewer::instanceRef().stopEventLoop();
        } );
}

} // namespace

#endif // !__EMSCRIPTEN__

namespace SmileInspectorApp
{

bool consumeScreenshotsBatchArgs( int& argc, char** argv, std::string& err )
{
    err.clear();
#ifndef __EMSCRIPTEN__
    gScreenshotsCasesRoot.reset();
    gScreenshotsFinalPosModelName.reset();

    int out = 1;
    for ( int i = 1; i < argc; ++i )
    {
        if ( std::strcmp( argv[i], "--screenshots" ) == 0 )
        {
            if ( i + 1 >= argc )
            {
                err = "Missing directory path after --screenshots.";
                return false;
            }
            std::filesystem::path dir( argv[i + 1] );
            std::error_code ec;
            if ( !std::filesystem::is_directory( dir, ec ) )
            {
                err = "Screenshots batch: path is not a directory: " + std::string( argv[i + 1] );
                return false;
            }
            std::error_code canonEc;
            std::filesystem::path resolved = std::filesystem::weakly_canonical( dir, canonEc );
            if ( canonEc )
                resolved = std::filesystem::absolute( dir );
            gScreenshotsCasesRoot = resolved;
            ++i;
            continue;
        }
        if ( std::strcmp( argv[i], "--final-pos-model" ) == 0 )
        {
            if ( i + 1 >= argc )
            {
                err = "Missing model name after --final-pos-model.";
                return false;
            }
            gScreenshotsFinalPosModelName = std::string( argv[i + 1] );
            ++i;
            continue;
        }
        argv[out++] = argv[i];
    }
    argc = out;

    // --final-pos-model only makes sense for a screenshots run; fail fast rather than ignore it.
    if ( gScreenshotsFinalPosModelName && !gScreenshotsCasesRoot )
    {
        err = "--final-pos-model is only valid together with --screenshots <dir>.";
        return false;
    }
#endif
    return true;
}

bool hasScreenshotsBatchRequest()
{
#ifndef __EMSCRIPTEN__
    return gScreenshotsCasesRoot.has_value();
#else
    return false;
#endif
}

void scheduleScreenshotsBatchIfNeeded()
{
#ifndef __EMSCRIPTEN__
    if ( !gScreenshotsCasesRoot )
        return;
    std::filesystem::path root = *gScreenshotsCasesRoot;
    std::optional<std::string> finalPosModelName = gScreenshotsFinalPosModelName;
    gScreenshotsCasesRoot.reset();
    gScreenshotsFinalPosModelName.reset();

    MR::CommandLoop::appendCommand(
        [root, finalPosModelName]() { tryStartScreenshotsBatchWhenReady_( root, finalPosModelName ); },
        MR::CommandLoop::StartPosition::AfterWindowAppear );
#endif
}

} // namespace SmileInspectorApp
