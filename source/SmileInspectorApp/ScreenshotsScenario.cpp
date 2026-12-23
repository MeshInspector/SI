// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ScreenshotsScenario.h"

#include "SmileInspectorCommonPlugins/PreviewScreenshots.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/MainThread.h"

#include "Utils/TaskLoopTimer.h"

#include "MRViewer/MRViewportGlobalBasis.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>

namespace
{

// No progress for so long ends run: open or capture that never comes back would hold it forever
constexpr auto cInactivityTimeout = std::chrono::minutes( 5 );
constexpr int cProgressCheckPeriodMs = 1000;

struct ScreenshotsArgs
{
    // none - <cases_root>/screenshots
    std::filesystem::path outputDirectory;
};

void sActivateMainJawPairIfPossible()
{
    if ( !DataModel::isCaseOpened() || DataModel::getJawPairCount() < 1 )
        return;
    const int mainIdx = DataModel::Case::instance().getMainJawPairIndex();
    if ( mainIdx >= 0 && mainIdx < DataModel::getJawPairCount() )
        DataModel::switchJawPair( mainIdx );
}

// Preview visibility preset for headless open: teeth crowns + generated gingiva, scans hidden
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

// Cases of run opened by context one by one, shot as PreviewScreenshots config says. Case that does not open is warning
// of report: run fails only without any case
class ScreenshotsScenario : public ConsoleTask::ConsoleScenarioWithOptions<ScreenshotsArgs>
{
public:
    std::string name() const override { return "screenshots"; }

    // only reads: case of CMS is locked only when lock_case asks
    ConsoleTask::CaseInput caseInput() const override { return { .count = ConsoleTask::CaseCount::Many }; }

    const std::vector<ConsoleTask::Option<ScreenshotsArgs>>& options() const override
    {
        static const std::vector<ConsoleTask::Option<ScreenshotsArgs>> options = {
            { .flag = "--output-directory",
              .key = "output_directory",
              .path = []( ScreenshotsArgs& a, const std::filesystem::path& v ) { a.outputDirectory = v; } },
        };
        return options;
    }

    MR::Expected<void> validate( const ConsoleTask::ConsoleScenarioParams& params ) const override
    {
        if ( params.casesRoot.empty() && args_.outputDirectory.empty() )
            return MR::unexpected(
                std::string( "screenshots of cases of the CMS have no cases_root to go to: give output_directory." ) );
        return {};
    }

    void run( ConsoleTask::ConsoleScenarioContext& ctx ) override
    {
        ctx_ = &ctx;
        const auto& params = ctx.params();
        if ( params.cases.empty() )
            return ctx.fail( "no .zip case files in " + PathUtils::pathToString( params.casesRoot ) );
        std::error_code ec;
        outDir_ = args_.outputDirectory.empty() ? std::filesystem::absolute( params.casesRoot, ec ) / "screenshots"
                                                : std::filesystem::absolute( args_.outputDirectory, ec );
        std::filesystem::create_directories( outDir_, ec );
        if ( ec )
            return ctx.fail(
                "cannot create output directory " + PathUtils::pathToString( outDir_ ) + ": " + ec.message() );
        ctx.report().outputDirectory = outDir_;
        lastProgress_ = std::chrono::steady_clock::now();
        progressCheck_.start(
            [this]()
            {
                Threading::MainThread::post( [this]() { checkProgress_(); } );
                return true;
            },
            cProgressCheckPeriodMs );
        Logs::info( "Screenshots: {} case(s) (PreviewScreenshots config).", params.cases.size() );
        // scene is drawn: as for workflow, window settles first
        ctx.afterHostSettles( [this]() { shootCases_(); } );
    }
private:
    void shootCases_()
    {
        ConsoleTask::runOverCases(
            *ctx_,
            [this](
                const ConsoleTask::CaseSource& source, const MR::Expected<void>& opened,
                std::function<void( ConsoleTask::CaseOutcome )> caseDone )
            { shoot_( source, opened, std::move( caseDone ) ); },
            [this]( const ConsoleTask::CaseTally& tally ) { endShooting_( tally ); } );
    }

    void endShooting_( const ConsoleTask::CaseTally& tally )
    {
        if ( done_ )
            return;
        end_();
        ctx_->succeed(
            fmt::format( "screenshots of {} of {} cases", tally.ok, tally.ok + tally.skipped + tally.failed ) );
    }

    void checkProgress_()
    {
        if ( done_ || std::chrono::steady_clock::now() - lastProgress_ <= cInactivityTimeout )
            return;
        end_();
        ctx_->failOnHungWork( fmt::format( "no progress in {} min at {}", cInactivityTimeout.count(), current_ ) );
    }

    void end_()
    {
        done_ = true;
        progressCheck_.stop();
    }

    void shoot_(
        const ConsoleTask::CaseSource& source, const MR::Expected<void>& opened,
        std::function<void( ConsoleTask::CaseOutcome )> caseDone )
    {
        if ( done_ )
            return;
        caseDone_ = std::move( caseDone );
        current_ = source.name();
        lastProgress_ = std::chrono::steady_clock::now();
        if ( !opened )
        {
            Logs::error( "Screenshots: failed to open {}: {}.", current_, opened.error() );
            ctx_->report().addWarning( "not opened: " + current_ );
            return endCase_( ConsoleTask::CaseOutcome::Failed );
        }
        // twice: what CaseOpened handlers post runs before capture
        Threading::MainThread::post( [this]() { Threading::MainThread::post( [this]() { capture_(); } ); } );
    }

    void capture_()
    {
        if ( done_ )
            return;
        lastProgress_ = std::chrono::steady_clock::now();
        if ( !DataModel::isCaseOpened() )
        {
            Logs::warn( "Screenshots: case not open at capture time for {}; skipping.", current_ );
            return endCase_( ConsoleTask::CaseOutcome::Skipped );
        }
        if ( !MR::Viewer::instanceRef().isGLInitialized() )
        {
            Logs::error( "Screenshots: OpenGL not ready; skipping {}.", current_ );
            return endCase_( ConsoleTask::CaseOutcome::Skipped );
        }
        sActivateMainJawPairIfPossible();
        // clean preview look: no global-basis gizmo in shots
        sHideGlobalBasisOnAllViewports();
        auto opts = PreviewScreenshots::optionsFromConfig();
        opts.applyVisibility = &sApplyPreviewVisibility;
        const auto files = PreviewScreenshots::captureOnGuiThread( outDir_, opts );
        Logs::info( "Screenshots: wrote {} screenshot(s) for {}.", files.size(), current_ );
        endCase_( ConsoleTask::CaseOutcome::Ok );
    }

    void endCase_( const ConsoleTask::CaseOutcome outcome )
    {
        lastProgress_ = std::chrono::steady_clock::now();
        auto caseDone = std::move( caseDone_ );
        caseDone_ = {};
        caseDone( outcome );
    }

    ConsoleTask::ConsoleScenarioContext* ctx_ = nullptr;
    std::filesystem::path outDir_;
    // of case being shot: runOverCases goes on once it is called
    std::function<void( ConsoleTask::CaseOutcome )> caseDone_;
    std::string current_;
    std::chrono::steady_clock::time_point lastProgress_;
    bool done_ = false;
    // last: stopped before members its callback reaches go
    Utils::Platform::TaskLoopTimer progressCheck_;
};

} // namespace

namespace SmileInspectorApp
{

std::unique_ptr<ConsoleTask::IConsoleScenario> makeScreenshotsScenario()
{
    return std::make_unique<ScreenshotsScenario>();
}

} // namespace SmileInspectorApp

#endif // !__EMSCRIPTEN__
