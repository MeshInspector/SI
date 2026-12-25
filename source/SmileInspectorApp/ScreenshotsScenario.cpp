// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ScreenshotsScenario.h"

#include "SmileInspectorCommonPlugins/PreviewScreenshots.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/MainThread.h"

#include "MRViewer/MRViewportGlobalBasis.h"

#include <filesystem>
#include <functional>
#include <memory>

namespace
{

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

// Preview visibility preset for headless open: teeth crowns + generated gingiva, scans hidden; scans while case has
// no teeth yet
void sApplyPreviewVisibility( const std::shared_ptr<DataModel::JawPair>& jp )
{
    const auto mask = MR::ViewportMask::all();
    Visibility::setJawScansVisible( !DataModel::hasTeeth( jp ), jp, mask );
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

// Cases of run opened by context one by one, shot as PreviewScreenshots config says. Case without shots is warning of
// report: run fails when none has any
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
                std::string( "screenshots without cases_root have no folder to go to: give output_directory." ) );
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
        const auto total = tally.ok + tally.skipped + tally.failed;
        if ( tally.ok == 0 )
            return ctx_->fail( fmt::format( "no screenshots of {} case(s)", total ) );
        ctx_->succeed( fmt::format( "screenshots of {} of {} cases", tally.ok, total ) );
    }

    // Current case ends without shots, @p reason goes to report
    void endCaseWithoutShots_( const ConsoleTask::CaseOutcome outcome, const std::string& reason )
    {
        Logs::error( "Screenshots: {}: {}.", current_, reason );
        ctx_->report().addWarning( current_ + ": " + reason );
        endCase_( outcome );
    }

    void shoot_(
        const ConsoleTask::CaseSource& source, const MR::Expected<void>& opened,
        std::function<void( ConsoleTask::CaseOutcome )> caseDone )
    {
        caseDone_ = std::move( caseDone );
        current_ = source.name();
        if ( !opened )
            return endCaseWithoutShots_( ConsoleTask::CaseOutcome::Failed, "not opened: " + opened.error() );
        // twice: what CaseOpened handlers post runs before capture
        Threading::MainThread::post( [this]() { Threading::MainThread::post( [this]() { capture_(); } ); } );
    }

    void capture_()
    {
        if ( !DataModel::isCaseOpened() )
            return endCaseWithoutShots_( ConsoleTask::CaseOutcome::Skipped, "case not open at capture time" );
        if ( !MR::Viewer::instanceRef().isGLInitialized() )
            return endCaseWithoutShots_( ConsoleTask::CaseOutcome::Skipped, "OpenGL not ready" );
        sActivateMainJawPairIfPossible();
        // clean preview look: no global-basis gizmo in shots
        sHideGlobalBasisOnAllViewports();
        auto opts = PreviewScreenshots::optionsFromConfig();
        opts.applyVisibility = &sApplyPreviewVisibility;
        const auto files = PreviewScreenshots::captureOnGuiThread( outDir_, opts );
        if ( files.empty() )
            return endCaseWithoutShots_( ConsoleTask::CaseOutcome::Failed, "no screenshot written" );
        Logs::info( "Screenshots: wrote {} screenshot(s) for {}.", files.size(), current_ );
        endCase_( ConsoleTask::CaseOutcome::Ok );
    }

    void endCase_( const ConsoleTask::CaseOutcome outcome )
    {
        auto caseDone = std::move( caseDone_ );
        caseDone_ = {};
        caseDone( outcome );
    }

    ConsoleTask::ConsoleScenarioContext* ctx_ = nullptr;
    std::filesystem::path outDir_;
    // of case being shot: runOverCases goes on once it is called
    std::function<void( ConsoleTask::CaseOutcome )> caseDone_;
    std::string current_;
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
