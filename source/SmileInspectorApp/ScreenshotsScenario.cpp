// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ScreenshotsScenario.h"

#include "SmileInspectorCommonPlugins/PreviewScreenshots.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/MainThread.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRViewer/MRViewportGlobalBasis.h"

#include <filesystem>
#include <functional>
#include <memory>

namespace
{

struct ScreenshotsArgs
{
    // none - <cases_root>/screenshots, or nowhere when shots go to CMS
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

// Cases of run opened by context one by one, shot as PreviewScreenshots config says. Case without all its shots fails,
// with warning of report
class ScreenshotsScenario : public ConsoleTask::ConsoleScenarioWithOptions<ScreenshotsArgs>
{
public:
    std::string name() const override { return "screenshots"; }

    ConsoleTask::RunSettings settings() const override { return { .uploadsFiles = true }; }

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
        if ( params.casesRoot.empty() && args_.outputDirectory.empty() && !params.settings.uploadResult )
            return MR::unexpected(
                std::string(
                    "screenshots without cases_root have no folder to go to: give output_directory or "
                    "upload_result." ) );
        return {};
    }

    void run( ConsoleTask::ConsoleScenarioContext& ctx ) override
    {
        ctx_ = &ctx;
        const auto& params = ctx.params();
        if ( params.cases.empty() )
            return ctx.fail( "no .zip case files in " + PathUtils::pathToString( params.casesRoot ) );
        if ( const auto made = makeOutputDirectory_( params ); !made )
            return ctx.fail( made.error() );
        Logs::info( "Screenshots: {} case(s) (PreviewScreenshots config).", params.cases.size() );
        // scene is drawn: as for workflow, window settles first
        ctx.afterHostSettles( [this]() { shootCases_(); } );
    }
private:
    // Shots that only go to CMS are kept in temporary folder of their case
    MR::Expected<void> makeOutputDirectory_( const ConsoleTask::ConsoleScenarioParams& params )
    {
        outDir_.clear();
        if ( params.casesRoot.empty() && args_.outputDirectory.empty() )
            return {};
        std::error_code ec;
        outDir_ = args_.outputDirectory.empty() ? std::filesystem::absolute( params.casesRoot, ec ) / "screenshots"
                                                : std::filesystem::absolute( args_.outputDirectory, ec );
        std::filesystem::create_directories( outDir_, ec );
        if ( ec )
            return MR::unexpected(
                "cannot create output directory " + PathUtils::pathToString( outDir_ ) + ": " + ec.message() );
        ctx_->report().outputDirectory = outDir_;
        ctx_->report().markStart( outDir_ );
        return {};
    }

    void shootCases_()
    {
        ConsoleTask::runOverCases(
            *ctx_,
            [this](
                const ConsoleTask::CaseSource& source, const MR::Expected<void>& opened,
                std::function<void( ConsoleTask::CaseResult )> caseDone )
            { shoot_( source, opened, std::move( caseDone ) ); },
            [this]( const ConsoleTask::CaseTally& tally ) { endShooting_( tally ); } );
    }

    void endShooting_( const ConsoleTask::CaseTally& tally )
    {
        if ( const auto result = ConsoleTask::resultOfCases( tally ); !result )
            return ctx_->fail( result.error() );
        ctx_->succeed( fmt::format( "screenshots of {} case(s), {} skipped", tally.ok, tally.skipped ) );
    }

    // Current case ends without its shots, @p reason goes to report
    void endCaseWithoutShots_( const ConsoleTask::CaseOutcome outcome, const std::string& reason )
    {
        Logs::error( "Screenshots: {}: {}.", current_, reason );
        ctx_->report().addWarning( current_ + ": " + reason );
        endCase_( { outcome, reason } );
    }

    void shoot_(
        const ConsoleTask::CaseSource& source, const MR::Expected<void>& opened,
        std::function<void( ConsoleTask::CaseResult )> caseDone )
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
            return endCaseWithoutShots_( ConsoleTask::CaseOutcome::Failed, "case not open at capture time" );
        if ( !MR::Viewer::instanceRef().isGLInitialized() )
            return endCaseWithoutShots_( ConsoleTask::CaseOutcome::Failed, "OpenGL not ready" );
        sActivateMainJawPairIfPossible();
        // clean preview look: no global-basis gizmo in shots
        sHideGlobalBasisOnAllViewports();
        auto opts = PreviewScreenshots::optionsFromConfig();
        opts.applyVisibility = &sApplyPreviewVisibility;
        auto folder = outDir_;
        if ( folder.empty() )
        {
            tmpDir_ = std::make_unique<MR::UniqueTemporaryFolder>();
            if ( !*tmpDir_ )
                return endCaseWithoutShots_( ConsoleTask::CaseOutcome::Failed, "no temporary folder for screenshots" );
            folder = *tmpDir_;
        }
        const auto shots = PreviewScreenshots::captureOnGuiThread( folder, opts );
        if ( shots.files.empty() )
            return endCaseWithoutShots_( ConsoleTask::CaseOutcome::Failed, "no screenshot written" );
        if ( shots.failed > 0 )
            return endCaseWithoutShots_(
                ConsoleTask::CaseOutcome::Failed,
                fmt::format( "{} of {} screenshots not written", shots.failed, shots.failed + shots.files.size() ) );
        Logs::info( "Screenshots: wrote {} screenshot(s) for {}.", shots.files.size(), current_ );
        ctx_->uploadFiles(
            shots.files, PreviewScreenshots::folderInCaseFromConfig(),
            [this]( const MR::Expected<void>& uploaded ) { onUploaded_( uploaded ); } );
    }

    void onUploaded_( const MR::Expected<void>& uploaded )
    {
        if ( !uploaded )
            return endCaseWithoutShots_( ConsoleTask::CaseOutcome::Failed, uploaded.error() );
        endCase_( ConsoleTask::CaseOutcome::Ok );
    }

    void endCase_( const ConsoleTask::CaseResult& result )
    {
        tmpDir_.reset();
        auto caseDone = std::move( caseDone_ );
        caseDone_ = {};
        caseDone( result );
    }

    ConsoleTask::ConsoleScenarioContext* ctx_ = nullptr;
    // empty - shots only go to CMS, from tmpDir_ of case being shot
    std::filesystem::path outDir_;
    std::unique_ptr<MR::UniqueTemporaryFolder> tmpDir_;
    // of case being shot: runOverCases goes on once it is called
    std::function<void( ConsoleTask::CaseResult )> caseDone_;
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
