// Desktop only: wasm has no command line to ask for a batch
#ifndef __EMSCRIPTEN__

#include "ScreenshotsBatchMode.h"

#include "SmileInspectorPlugins/FinalPosPlugin.h"

#include "SmileInspectorCommonPlugins/PreviewScreenshots.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/ConsoleTask.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/ml/FinalPosAiModels.h"

#include "DataModel/Case.h"
#include "DataModel/DataModelUtils.h"

#include "Utils/Logs.h"
#include "Utils/TaskLoopTimer.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewportGlobalBasis.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{

// No progress for so long ends the batch: an async open or save whose callback never fires would hold it forever
constexpr int kBatchInactivityTimeoutSec = 300;

// What the command line asks of the batch
struct ScreenshotsRequest
{
    std::filesystem::path casesRoot;
    // When set (--final-pos-model), recompute AI Final Position with this model before each case's shots.
    std::optional<std::string> finalPosModelName;
    // where the shots go; none - <casesRoot>/screenshots
    std::filesystem::path outputDirectory;
};
// What consumeScreenshotsBatchArgs took, till the batch is scheduled; none - no batch
std::optional<ScreenshotsRequest> gScreenshotsRequest;

// How a batch ended: its report.json, when a task asked for one, and the exit code of the application
struct ScreenshotsEnd
{
    ConsoleTask::Report report;
    // none - no batch ended
    std::optional<int> exitCode;

    void end( const bool ok, const std::string& message )
    {
        report.write( ok, message );
        exitCode = ok ? 0 : 1;
    }
};
ScreenshotsEnd gScreenshotsEnd;

// Hard-termination guard for async open/save callbacks that may never fire: checked by timer once a second, every
// progress step beats it, disarmed on completion. No frames are drawn for it - a post wakes the waiting loop
class BatchWatchdog
{
public:
    explicit BatchWatchdog( const Threading::MainThread& mainThread ) : mainThread_( mainThread )
    {
        beat();
        timer_.start( [this]() { return check_(); }, 1000 );
    }

    void beat() { lastProgress_ = std::chrono::steady_clock::now().time_since_epoch().count(); }

    // Normal completion: the runner is stopping the loop itself, so stop watching.
    void disarm() { timer_.stop(); }

    // The batch was aborted: what is still queued of it does nothing, as the queue is drained after stopEventLoop too
    bool aborted() const { return aborted_; }
private:
    // timer's thread: the case is closed and the loop stopped on the main thread
    bool check_()
    {
        const auto idle = std::chrono::steady_clock::now() -
            std::chrono::steady_clock::time_point( std::chrono::steady_clock::duration( lastProgress_.load() ) );
        if ( idle <= std::chrono::seconds( kBatchInactivityTimeoutSec ) )
            return true;
        Logs::error(
            "Screenshots batch: no progress for {} s (stuck async step?); aborting to guarantee termination.",
            kBatchInactivityTimeoutSec );
        aborted_ = true;
        mainThread_.post(
            []()
            {
                gScreenshotsEnd.end(
                    false, fmt::format( "no progress for {} s, the batch aborted", kBatchInactivityTimeoutSec ) );
                if ( DataModel::isCaseOpened() )
                    CaseManagement::closeCase( true );
                MR::Viewer::instanceRef().stopEventLoop();
            } );
        return false;
    }

    Threading::MainThread mainThread_;
    std::atomic<std::chrono::steady_clock::rep> lastProgress_{ 0 };
    std::atomic<bool> aborted_{ false };
    Utils::Platform::TaskLoopTimer timer_;
};

class ScreenshotsBatchRunner : public std::enable_shared_from_this<ScreenshotsBatchRunner>
{
public:
    // finalPosModelId (non-empty): recompute AI Final Position per case before capture.
    ScreenshotsBatchRunner(
        const Threading::MainThread& mainThread, std::filesystem::path casesRoot, std::filesystem::path outDir,
        std::string finalPosModelId, std::shared_ptr<BatchWatchdog> watchdog );

    void start()
    {
        if ( caseFiles_.empty() )
        {
            const std::string error = "no .zip case files in " + PathUtils::pathToString( casesRoot_ );
            Logs::warn( "Screenshots batch: {}.", error );
            finish_( MR::unexpected( error ) );
            return;
        }
        Logs::info(
            "Screenshots batch: {} case(s) under {} (PreviewScreenshots config{}).", caseFiles_.size(),
            PathUtils::pathToString( casesRoot_ ),
            finalPosModelId_.empty() ? "" : ", AI Final Position recompute per case" );
        openAtIndex_( 0 );
    }
private:
    // behind what the running command posted, in the same drain of the queue - no frame in between; the batch started
    // after the window appeared, so no position is needed
    void deferToMainThread_( std::function<void()> fn ) { mainThread_.post( std::move( fn ) ); }

    bool aborted_() const { return watchdog_ && watchdog_->aborted(); }

    // the end of the batch, as its report says it
    void finish_( const MR::Expected<void>& done = {} );

    void openAtIndex_( size_t index )
    {
        if ( aborted_() )
            return;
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
            "Screenshots batch: opening ({}/{}) {}.", index + 1, caseFiles_.size(),
            PathUtils::pathToString( casePath ) );

        const auto self = shared_from_this();
        const auto opened = CaseManagement::openCaseSync(
            casePath, DataModel::CaseFileType::Default, /*openCaseLocally=*/true, Threading::MainThread::viewer(),
            /*sendSignal=*/true );
        if ( !opened )
        {
            Logs::error(
                "Screenshots batch: failed to open {}: {}.", PathUtils::pathToString( casePath ), opened.error() );
            gScreenshotsEnd.report.addWarning( "not opened: " + PathUtils::pathToString( casePath.filename() ) );
            if ( DataModel::isCaseOpened() )
                CaseManagement::closeCase( true );
            deferToMainThread_( [self, next = index + 1]() { self->openAtIndex_( next ); } );
            return;
        }
        // Defer twice so what CaseOpened handlers post runs before capture.
        deferToMainThread_(
            [self, index, casePath]()
            { self->deferToMainThread_( [self, index, casePath]() { self->onCaseOpened_( index, casePath ); } ); } );
    }

    void advanceToNext_( size_t index )
    {
        if ( DataModel::isCaseOpened() )
            CaseManagement::closeCase( true );
        deferToMainThread_( [self = shared_from_this(), next = index + 1]() { self->openAtIndex_( next ); } );
    }

    void onCaseOpened_( size_t index, const std::filesystem::path& casePath );

    // Captures the open case via the shared PreviewScreenshots core, then closes it and queues the next.
    void captureAndAdvance_( size_t index, const std::filesystem::path& casePath );

    Threading::MainThread mainThread_;
    std::filesystem::path casesRoot_;
    std::filesystem::path outDir_;
    std::string finalPosModelId_;
    std::shared_ptr<BatchWatchdog> watchdog_;
    std::vector<std::filesystem::path> caseFiles_;
};

// Options of the batch: --flag value or --flag=value, or the key in a task; the folder is checked once all are read
const std::vector<ConsoleTask::Option<ScreenshotsRequest>>& sScreenshotsOptions()
{
    static const std::vector<ConsoleTask::Option<ScreenshotsRequest>> options = {
        { .flag = "--screenshots",
          .key = "cases_root",
          .path = []( ScreenshotsRequest& r, const std::filesystem::path& p ) { r.casesRoot = p; } },
        { .flag = "--final-pos-model",
          .key = "final_pos_model",
          .text =
              []( ScreenshotsRequest& r, const std::string& v )
          {
              if ( v.empty() )
                  return std::string( "--final-pos-model needs a model name." );
              r.finalPosModelName = v;
              return std::string{};
          } },
    };
    return options;
}

void sActivateMainJawPairIfPossible()
{
    if ( !DataModel::isCaseOpened() || DataModel::getJawPairCount() < 1 )
        return;
    const int mainIdx = DataModel::Case::instance().getMainJawPairIndex();
    if ( mainIdx >= 0 && mainIdx < DataModel::getJawPairCount() )
        DataModel::switchJawPair( mainIdx );
}

bool sHasPresentedTeethOnMainJawPair()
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
void sApplyPreviewVisibility( const std::shared_ptr<DataModel::JawPair>& jp )
{
    const auto mask = MR::ViewportMask::all();
    Visibility::setJawScansVisible( false, jp, mask );
    Visibility::setGingivaScansVisible( false, jp, mask );
    Visibility::setOriginalScansVisible( false, jp, mask );
    Visibility::setTeethTreesVisible( true, jp, mask );
    Visibility::setGingivasVisible( true, jp, mask );
}

void sHideGlobalBasisOnAllViewports()
{
    auto& viewer = MR::Viewer::instanceRef();
    if ( !viewer.globalBasis )
        return;
    for ( auto& vp : viewer.viewport_list )
        vp.showGlobalBasis( false );
}

// Refused: the reason for the caller, and for the report of a task that asked for one
bool sRefuse( std::string& err, std::string reason )
{
    // the code is the 2 of wrong arguments, which main returns
    gScreenshotsEnd.report.write( false, reason );
    err = std::move( reason );
    return false;
}

// What of a task --task names is for the batch: one asking for "screenshots"; none - it is another run's
std::optional<ConsoleTask::Reader> sScreenshotsTask( const std::string& taskPath )
{
    auto task = ConsoleTask::Reader::load( ConsoleTask::pathOf( taskPath ) );
    // not readable: --run reads it and says why
    if ( !task )
        return std::nullopt;
    std::string scenario;
    task->text( "scenario", scenario );
    if ( scenario != "screenshots" )
        return std::nullopt;
    return std::move( *task );
}

void sFinishBatchAndStopViewer()
{
    if ( DataModel::isCaseOpened() )
        CaseManagement::closeCase( true );
    MR::Viewer::instanceRef().stopEventLoop();
}

void sStartScreenshotsRunner(
    const Threading::MainThread& mainThread, std::filesystem::path root, std::filesystem::path outDir,
    std::string finalPosModelId, std::shared_ptr<BatchWatchdog> watchdog )
{
    auto runner = std::make_shared<ScreenshotsBatchRunner>(
        mainThread, std::move( root ), std::move( outDir ), std::move( finalPosModelId ), std::move( watchdog ) );
    runner->start();
}

// Once application is initialized and the window has appeared: screenshots are drawn
void sStartScreenshotsBatch(
    const Threading::MainThread& mainThread, std::filesystem::path root, std::filesystem::path outDir,
    std::optional<std::string> finalPosModelName )
{
    // Armed only now so the startup wait isn't counted as inactivity.
    auto watchdog = std::make_shared<BatchWatchdog>( mainThread );

    if ( !finalPosModelName )
    {
        sStartScreenshotsRunner(
            mainThread, std::move( root ), std::move( outDir ), /*finalPosModelId=*/std::string{}, watchdog );
        return;
    }

    // --final-pos-model: resolve the model name to an id once, up front; abort the whole batch if it can't be resolved.
    auto* finalPos = FinalPosPlugin::instance();
    if ( !finalPos )
    {
        Logs::error(
            "Screenshots batch: --final-pos-model given but the Final Position plugin is unavailable; no cases processed." );
        gScreenshotsEnd.end( false, "the Final Position plugin is unavailable" );
        watchdog->disarm();
        MR::Viewer::instanceRef().stopEventLoop();
        return;
    }

    const std::string modelName = *finalPosModelName;
    Logs::info( "Screenshots batch: resolving AI Final Position model '{}'...", modelName );
    FinalPosAiModels::resolveModelByName(
        modelName,
        [mainThread, root = std::move( root ), outDir = std::move( outDir ),
         watchdog]( const std::string& modelId ) mutable
        {
            watchdog->beat();
            Logs::info( "Screenshots batch: AI Final Position model resolved (id '{}').", modelId );
            sStartScreenshotsRunner( mainThread, std::move( root ), std::move( outDir ), modelId, watchdog );
        },
        [watchdog]( const std::string& err )
        {
            Logs::error( "Screenshots batch: {}; no cases processed.", err );
            gScreenshotsEnd.end( false, err );
            watchdog->disarm();
            MR::Viewer::instanceRef().stopEventLoop();
        } );
}

// Members that call the helpers above are defined after them
ScreenshotsBatchRunner::ScreenshotsBatchRunner(
    const Threading::MainThread& mainThread, std::filesystem::path casesRoot, std::filesystem::path outDir,
    std::string finalPosModelId, std::shared_ptr<BatchWatchdog> watchdog )
  : mainThread_( mainThread ), casesRoot_( std::move( casesRoot ) ), outDir_( std::move( outDir ) ),
    finalPosModelId_( std::move( finalPosModelId ) ), watchdog_( std::move( watchdog ) )
{
    std::error_code ec;
    std::filesystem::create_directories( outDir_, ec );
    if ( ec )
        Logs::error(
            "Screenshots batch: cannot create output directory {}: {}.", PathUtils::pathToString( outDir_ ),
            ec.message() );

    std::error_code iterEc;
    for ( std::filesystem::directory_iterator it( casesRoot_, iterEc );
          !iterEc && it != std::filesystem::directory_iterator(); it.increment( iterEc ) )
    {
        const auto& p = it->path();
        if ( !it->is_regular_file() )
            continue;
        if ( !PathUtils::hasExtension( p, PathUtils::FileExtension::Zip ) )
            continue;
        caseFiles_.push_back( p );
    }
    if ( iterEc )
        Logs::error(
            "Screenshots batch: cannot read directory {}: {}.", PathUtils::pathToString( casesRoot_ ),
            iterEc.message() );

    std::sort( caseFiles_.begin(), caseFiles_.end() );
}

void ScreenshotsBatchRunner::finish_( const MR::Expected<void>& done )
{
    if ( watchdog_ )
        watchdog_->disarm();
    gScreenshotsEnd.end( done.has_value(), done ? std::string{} : done.error() );
    sFinishBatchAndStopViewer();
}

void ScreenshotsBatchRunner::onCaseOpened_( size_t index, const std::filesystem::path& casePath )
{
    if ( aborted_() )
        return;
    if ( watchdog_ )
        watchdog_->beat();

    if ( !DataModel::isCaseOpened() )
    {
        Logs::error(
            "Screenshots batch: success callback without open case; skipping {}.",
            PathUtils::pathToString( casePath ) );
        deferToMainThread_( [self = shared_from_this(), next = index + 1]() { self->openAtIndex_( next ); } );
        return;
    }

    if ( !MR::Viewer::instanceRef().isGLInitialized() )
    {
        Logs::error( "Screenshots batch: OpenGL not ready; skipping {}.", PathUtils::pathToString( casePath ) );
        advanceToNext_( index );
        return;
    }

    sActivateMainJawPairIfPossible();

    // No model requested, or no teeth to predict: capture directly without AI Final Position.
    if ( finalPosModelId_.empty() || !sHasPresentedTeethOnMainJawPair() )
    {
        captureAndAdvance_( index, casePath );
        return;
    }

    auto* finalPos = FinalPosPlugin::instance();
    if ( !finalPos )
    {
        Logs::error(
            "Screenshots batch: Final Position plugin unavailable; cannot run --final-pos-model for {}; skipping.",
            PathUtils::pathToString( casePath ) );
        advanceToNext_( index );
        return;
    }

    Logs::info(
        "Screenshots batch: running AI Final Position (model id '{}') for {}.", finalPosModelId_,
        PathUtils::pathToString( casePath ) );
    finalPos->runAiFinalPositionPredictionHeadless(
        finalPosModelId_,
        [self = shared_from_this(), index, casePath]()
        {
            // Let what applying the final transforms posted run before capturing.
            self->deferToMainThread_( [self, index, casePath]() { self->captureAndAdvance_( index, casePath ); } );
        },
        [self = shared_from_this(), index, casePath]( const std::string& err )
        {
            Logs::error(
                "Screenshots batch: AI Final Position failed for {}: {}; skipping case.",
                PathUtils::pathToString( casePath ), err );
            gScreenshotsEnd.report.addWarning(
                "AI Final Position failed: " + PathUtils::pathToString( casePath.filename() ) );
            self->advanceToNext_( index );
        } );
}

void ScreenshotsBatchRunner::captureAndAdvance_( size_t index, const std::filesystem::path& casePath )
{
    if ( aborted_() )
        return;
    if ( watchdog_ )
        watchdog_->beat();

    // Runs deferred, so the case may have been closed meanwhile (e.g. watchdog abort); don't capture a closed case.
    if ( !DataModel::isCaseOpened() )
    {
        Logs::warn(
            "Screenshots batch: case not open at capture time for {}; skipping.", PathUtils::pathToString( casePath ) );
        advanceToNext_( index );
        return;
    }

    // Clean preview look: no global-basis gizmo in the shots.
    sHideGlobalBasisOnAllViewports();

    auto opts = PreviewScreenshots::optionsFromConfig();
    opts.applyVisibility = &sApplyPreviewVisibility;

    // We are already on the GUI thread here (deferred via CommandLoop), so call the core directly.
    const auto files = PreviewScreenshots::captureOnGuiThread( outDir_, opts );
    Logs::info(
        "Screenshots batch: wrote {} screenshot(s) for {}.", files.size(), PathUtils::pathToString( casePath.stem() ) );

    advanceToNext_( index );
}

} // namespace

namespace SmileInspectorApp
{

bool consumeScreenshotsBatchArgs( int& argc, char** argv, std::string& err )
{
    err.clear();
    gScreenshotsRequest.reset();

    ScreenshotsRequest req;
    std::optional<ConsoleTask::Reader> task;
    bool sawFlag = false;
    // what is none of the batch's flags stays for the viewer, and --task of another scenario for --run
    int out = 1;
    for ( int i = 1; i < argc; ++i )
    {
        if ( !task && ConsoleTask::matchesFlag( argv[i], "--task" ) )
        {
            const int first = i;
            if ( const auto value = ConsoleTask::takeFlagValue( argc, argv, i, "--task" ) )
                task = sScreenshotsTask( *value );
            if ( !task )
                for ( int k = first; k <= i; ++k )
                    argv[out++] = argv[k];
            continue;
        }
        const auto option = ConsoleTask::takeOption( argc, argv, i, sScreenshotsOptions(), req );
        if ( !option )
        {
            err = option.error();
            return false;
        }
        if ( *option )
            sawFlag = true;
        else
            argv[out++] = argv[i];
    }
    argc = out;

    if ( task )
    {
        task->path( "output_status", gScreenshotsEnd.report.statusPath );
        gScreenshotsEnd.report.task = "screenshots";
        if ( sawFlag )
            return sRefuse(
                err, "--task carries the parameters of the screenshots: give them in the file, not as flags." );
        std::vector<std::string> known{ "scenario", "output_status", "output_directory" };
        ConsoleTask::readOptions( *task, sScreenshotsOptions(), req, known );
        task->path( "output_directory", req.outputDirectory );
        if ( const auto unknown = ConsoleTask::unknownMembers( task->json(), known ); !unknown.empty() )
        {
            gScreenshotsEnd.report.unknownFields["task"] = unknown;
            Logs::warn( "Screenshots batch: ignored task fields {}", unknown.toStyledString() );
        }
        if ( const auto read = task->result(); !read )
            return sRefuse( err, read.error() );
        if ( req.casesRoot.empty() )
            return sRefuse( err, "the task of the screenshots names no \"cases_root\"." );
    }

    if ( req.casesRoot.empty() )
    {
        // --final-pos-model only makes sense for a screenshots run; fail fast rather than ignore it.
        if ( req.finalPosModelName )
        {
            err = "--final-pos-model is only valid together with --screenshots <dir>.";
            return false;
        }
        return true;
    }
    std::error_code ec;
    if ( !std::filesystem::is_directory( req.casesRoot, ec ) )
        return sRefuse(
            err, "Screenshots batch: path is not a directory: " + PathUtils::pathToString( req.casesRoot ) );
    if ( auto resolved = std::filesystem::weakly_canonical( req.casesRoot, ec ); !ec )
        req.casesRoot = std::move( resolved );
    else
        req.casesRoot = std::filesystem::absolute( req.casesRoot );
    if ( req.outputDirectory.empty() )
        req.outputDirectory = req.casesRoot / "screenshots";
    else
        req.outputDirectory = std::filesystem::absolute( req.outputDirectory, ec );
    gScreenshotsEnd.report.outputDirectory = req.outputDirectory;
    gScreenshotsRequest = std::move( req );
    return true;
}

std::optional<int> screenshotsBatchExitCode()
{
    return gScreenshotsEnd.exitCode;
}

bool hasScreenshotsBatchRequest()
{
    return gScreenshotsRequest.has_value();
}

void scheduleScreenshotsBatchIfNeeded( const Threading::MainThread& mainThread )
{
    if ( !gScreenshotsRequest )
        return;
    std::filesystem::path root = std::move( gScreenshotsRequest->casesRoot );
    std::filesystem::path outDir = std::move( gScreenshotsRequest->outputDirectory );
    std::optional<std::string> finalPosModelName = std::move( gScreenshotsRequest->finalPosModelName );
    gScreenshotsRequest.reset();

    // GL is initialized long before the window appears, and so may the application be: the batch starts only after the
    // window has appeared
    Application::whenInitialized(
        mainThread,
        [mainThread, root, outDir, finalPosModelName]()
        {
            MR::CommandLoop::appendCommand(
                [mainThread, root, outDir, finalPosModelName]()
                { sStartScreenshotsBatch( mainThread, root, outDir, finalPosModelName ); },
                MR::CommandLoop::StartPosition::AfterWindowAppear );
        } );
}

} // namespace SmileInspectorApp

#endif // !__EMSCRIPTEN__
