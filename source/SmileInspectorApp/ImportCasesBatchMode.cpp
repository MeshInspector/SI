#include "ImportCasesBatchMode.h"

#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"

#include "DataModel/Case.h"
#include "DataModel/DataModelUtils.h"

#include "Utils/Logs.h"

#include "MRMesh/MRStringConvert.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewerSignals.h"

#include <boost/signals2/connection.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Desktop-only batch importer; no-op in WASM (no headless CLI / Viewer event loop there).
#ifndef __EMSCRIPTEN__

namespace
{

std::optional<std::filesystem::path> gImportCasesRoot;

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

// Hard-termination guard for async open/save (upload) callbacks that may never fire. Ticks per frame on postDraw;
// disarmed on completion. Deliberately does NOT force redraws (it rides the open/save ProgressBar frames), so a
// fully-idle loop can't tick - acceptable, as the stalls we guard against happen during those progress-bar ops.
constexpr int kImportInactivityTimeoutSec = 300;

class BatchWatchdog
{
public:
    BatchWatchdog() : lastProgress_( std::chrono::steady_clock::now() )
    {
        conn_ = MR::Viewer::instanceRef().signals().postDrawSignal.connect( [this]() { onFrame_(); } );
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
        if ( std::chrono::steady_clock::now() - lastProgress_ <= std::chrono::seconds( kImportInactivityTimeoutSec ) )
            return; // within timeout; no forced redraw - tick on whatever frames the app already draws
        active_ = false;
        Logs::error(
            "Import cases batch: no progress for {} s (stuck CMS open/upload?); aborting to guarantee termination.",
            kImportInactivityTimeoutSec );
        if ( DataModel::isCaseOpened() )
            CaseManagement::closeCase( true );
        MR::Viewer::instanceRef().stopEventLoop();
        conn_.disconnect();
    }

    std::chrono::steady_clock::time_point lastProgress_;
    bool active_ = true;
    boost::signals2::scoped_connection conn_;
};

class ImportCasesBatchRunner : public std::enable_shared_from_this<ImportCasesBatchRunner>
{
public:
    ImportCasesBatchRunner( std::filesystem::path casesRoot, std::shared_ptr<BatchWatchdog> watchdog )
      : casesRoot_( std::move( casesRoot ) ), watchdog_( std::move( watchdog ) )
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
            // Skip dot-prefixed archives (e.g. macOS AppleDouble "._case.zip"), which are not real cases.
            const auto name = p.filename().string();
            if ( !name.empty() && name[0] == '.' )
                continue;
            caseFiles_.push_back( p );
        }
        if ( iterEc )
            Logs::error(
                "Import cases batch: cannot read directory {}: {}.", MR::utf8string( casesRoot_ ), iterEc.message() );

        std::sort( caseFiles_.begin(), caseFiles_.end() );
    }

    void start()
    {
        if ( caseFiles_.empty() )
        {
            Logs::warn( "Import cases batch: no .zip case files in {}.", MR::utf8string( casesRoot_ ) );
            finish_();
            return;
        }

        Logs::info( "Import cases batch: {} case(s) under {}.", caseFiles_.size(), MR::utf8string( casesRoot_ ) );
        openAtIndex( 0 );
    }
private:
    void deferToNextFrame( std::function<void()> fn )
    {
        MR::CommandLoop::appendCommand( std::move( fn ), MR::CommandLoop::StartPosition::AfterWindowAppear );
    }

    void beat_()
    {
        if ( watchdog_ )
            watchdog_->beat();
    }

    void finish_()
    {
        Logs::info(
            "Import cases batch: finished. OK={} FAIL={} SKIP={} (of {}).", okCount_, failCount_, skipCount_,
            caseFiles_.size() );
        if ( watchdog_ )
            watchdog_->disarm();
        finishBatchAndStopViewer();
    }

    void advanceToNext_( size_t index )
    {
        closeOpenedCaseIfAny();
        deferToNextFrame( [self = shared_from_this(), next = index + 1]() { self->openAtIndex( next ); } );
    }

    void openAtIndex( size_t index )
    {
        if ( index >= caseFiles_.size() )
        {
            finish_();
            return;
        }

        beat_();
        closeOpenedCaseIfAny();

        const auto casePath = caseFiles_[index];
        Logs::info(
            "Import cases batch: opening ({}/{}) {}.", index + 1, caseFiles_.size(), MR::utf8string( casePath ) );

        const auto opened = CaseManagement::openCaseSync(
            casePath, DataModel::CaseFileType::Default, /*openCaseLocally=*/true, Threading::MainThread::viewer(),
            /*sendSignal=*/true );
        if ( !opened )
        {
            Logs::error( "Import cases batch: failed to open {}: {}.", MR::utf8string( casePath ), opened.error() );
            ++failCount_;
            advanceToNext_( index );
            return;
        }
        // Ensure what CaseOpened set going settled before CMS operations.
        deferToNextFrame(
            [self = shared_from_this(), index, casePath]()
            { self->deferToNextFrame( [self, index, casePath]() { self->onCaseOpened( index, casePath ); } ); } );
    }

    void onCaseOpened( size_t index, const std::filesystem::path& casePath )
    {
        beat_();

        if ( !DataModel::isCaseOpened() )
        {
            Logs::error( "Import cases batch: no opened case after success callback: {}.", MR::utf8string( casePath ) );
            ++failCount_;
            advanceToNext_( index );
            return;
        }

        if ( DataModel::isCaseLocked() )
        {
            Logs::warn( "Import cases batch: case is locked; skipping CMS import for {}.", MR::utf8string( casePath ) );
            ++skipCount_;
            advanceToNext_( index );
            return;
        }

        // a request to the server, so on a worker: the main thread would stand still for its whole wait. The worker
        // reads its own copy of the card, an object of the scene, which clone() makes
        const auto metadata =
            std::dynamic_pointer_cast<DataModel::CaseMetadata>( DataModel::Case::instance().getCaseMetadata().clone() );
        Threading::runInBackground(
            Threading::MainThread::viewer(),
            [metadata]() -> MR::Expected<WebServices::CaseDataResult>
            {
                // Backstop: a throw would get lost on the worker and the open->next chain would never go on
                try
                {
                    return WebServices::createCase( *metadata );
                }
                catch ( const std::exception& e )
                {
                    return MR::unexpected( std::string( e.what() ) );
                }
            },
            [self = shared_from_this(), index,
             casePath]( const MR::Expected<WebServices::CaseDataResult>& createResult )
            { self->onCreatedInCms_( index, casePath, createResult ); } );
    }

    // main thread, once the case has a record in the CMS: it becomes that case and is saved there
    void onCreatedInCms_(
        size_t index, const std::filesystem::path& casePath,
        const MR::Expected<WebServices::CaseDataResult>& createResult )
    {
        // Backstop: a throw here would escape the CommandLoop command and break the open->next chain; log and continue.
        try
        {
            auto& theCase = DataModel::Case::instance();
            if ( !createResult )
            {
                Logs::error(
                    "Import cases batch: createCase failed for {}: {}.", MR::utf8string( casePath ),
                    createResult.error() );
                ++failCount_;
                advanceToNext_( index );
                return;
            }

            const std::string cloudId = createResult->code;
            theCase.invalidateCaseFolder();
            theCase.setCaseFileName(
                DataModel::composeCaseFileNameForCMSWithExtension( cloudId, DataModel::CaseFileType::Default ) );
            theCase.setCloudCMSId( cloudId );

            const std::string inProgress =
                CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS );
            theCase.setCaseStatus( inProgress );
            beat_();

            // Save the Viewer preview (.otps) too, like a normal save, so imported CMS cases are viewable. This flag
            // only gates Case::savePreview (serializeObjectTree); it renders nothing, so it can't cause the render-time
            // crash.
            CaseManagement::saveCaseWithProgress(
                { .saveViewerPreviewFile = CaseManagement::isSaveViewerPreviewFileEveryCaseSaving() },
                [self = shared_from_this(), index, cloudId, inProgress, casePath]()
                {
                    self->beat_();
                    Threading::runInBackground(
                        Threading::MainThread::viewer(),
                        [cloudId, inProgress]() { return WebServices::setCaseStatus( cloudId, inProgress ); },
                        [self, index, cloudId, casePath]( const MR::Expected<WebServices::CaseDataResult>& resStatus )
                        {
                            if ( !resStatus )
                                Logs::warn(
                                    "Import cases batch: setCaseStatus failed for {} ({}): {}.",
                                    MR::utf8string( casePath ), cloudId, resStatus.error() );

                            Logs::info(
                                "Import cases batch: imported {} as CMS case {}.", MR::utf8string( casePath ),
                                cloudId );
                            ++self->okCount_;
                            self->advanceToNext_( index );
                        } );
                },
                [self = shared_from_this(), index, casePath]( const std::string& error )
                {
                    // createCase already made a cloud record; a failed upload leaves it empty IN_PROGRESS (no CMS
                    // delete API to roll back). Logged for manual cleanup.
                    Logs::error(
                        "Import cases batch: save/upload failed for {}: {}.", MR::utf8string( casePath ), error );
                    ++self->failCount_;
                    self->advanceToNext_( index );
                } );
        }
        catch ( const std::exception& e )
        {
            Logs::error(
                "Import cases batch: unexpected error importing {}: {}.", MR::utf8string( casePath ), e.what() );
            ++failCount_;
            advanceToNext_( index );
        }
    }

    std::filesystem::path casesRoot_;
    std::shared_ptr<BatchWatchdog> watchdog_;
    std::vector<std::filesystem::path> caseFiles_;
    size_t okCount_ = 0;
    size_t failCount_ = 0;
    size_t skipCount_ = 0;
};

/// Wait for preload (OpenCasePlugin) and GL (ScreenshotsBatchRunner) so the first open doesn't race autosave restore.
void tryStartImportCasesBatchWhenReady_( std::filesystem::path root )
{
    if ( !Application::isInitialized() )
    {
        MR::CommandLoop::appendCommand(
            [root = std::move( root )]() mutable { tryStartImportCasesBatchWhenReady_( std::move( root ) ); },
            MR::CommandLoop::StartPosition::AfterWindowAppear );
        return;
    }
    auto& viewer = MR::Viewer::instanceRef();
    if ( !viewer.isGLInitialized() )
    {
        MR::CommandLoop::appendCommand(
            [root = std::move( root )]() mutable { tryStartImportCasesBatchWhenReady_( std::move( root ) ); },
            MR::CommandLoop::StartPosition::AfterWindowAppear );
        return;
    }

    // Armed only now (viewer ready) so the preload/GL startup wait isn't counted as inactivity.
    auto watchdog = std::make_shared<BatchWatchdog>();
    auto runner = std::make_shared<ImportCasesBatchRunner>( std::move( root ), watchdog );
    runner->start();
}

} // namespace

#endif // !__EMSCRIPTEN__

namespace SmileInspectorApp
{

bool consumeImportCasesBatchArgs( int& argc, char** argv, std::string& err )
{
    err.clear();
#ifndef __EMSCRIPTEN__
    gImportCasesRoot.reset();

    int out = 1;
    for ( int i = 1; i < argc; ++i )
    {
        if ( std::strcmp( argv[i], "--import-cases" ) == 0 )
        {
            if ( i + 1 >= argc )
            {
                err = "Missing directory path after --import-cases.";
                return false;
            }
            std::filesystem::path dir( argv[i + 1] );
            std::error_code ec;
            if ( !std::filesystem::is_directory( dir, ec ) )
            {
                err = "Import cases batch: path is not a directory: " + std::string( argv[i + 1] );
                return false;
            }
            std::error_code canonEc;
            std::filesystem::path resolved = std::filesystem::weakly_canonical( dir, canonEc );
            if ( canonEc )
                resolved = std::filesystem::absolute( dir );
            gImportCasesRoot = resolved;
            ++i;
            continue;
        }
        argv[out++] = argv[i];
    }
    argc = out;
#endif
    return true;
}

bool hasImportCasesBatchRequest()
{
#ifndef __EMSCRIPTEN__
    return gImportCasesRoot.has_value();
#else
    return false;
#endif
}

void scheduleImportCasesBatchIfNeeded()
{
#ifndef __EMSCRIPTEN__
    if ( !gImportCasesRoot )
        return;
    const std::filesystem::path root = *gImportCasesRoot;
    gImportCasesRoot.reset();

    MR::CommandLoop::appendCommand(
        [root]() { tryStartImportCasesBatchWhenReady_( root ); }, MR::CommandLoop::StartPosition::AfterWindowAppear );
#endif
}

} // namespace SmileInspectorApp
