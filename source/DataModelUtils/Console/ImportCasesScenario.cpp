// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "CaseConsoleOps.h"
#include "ConsoleModeArgs.h"
#include "ConsoleScenario.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"

#include "Utils/TaskLoopTimer.h"

#include <chrono>

namespace
{

// case that shows no progress for so long ends run: upload that hangs would hold it forever
constexpr auto cCaseTimeout = std::chrono::minutes( 10 );
constexpr int cProgressCheckPeriodMs = 10000;

// Each case into CMS of account the run signed in to. Case goes in steps - open on main thread, record and upload on
// worker, as main thread of application may not wait for them - so what workers hand to main thread runs between them
class ImportCasesScenario : public ConsoleTask::ConsoleScenarioWithOptions<ConsoleTask::ModeArgs>
{
public:
    std::string name() const override { return "import-cases"; }

    const std::vector<ConsoleTask::Option<ConsoleTask::ModeArgs>>& options() const override
    {
        static const auto options = ConsoleTask::modeOptions( { "case", "cases_root" } );
        return options;
    }

    MR::Expected<void> validate( const ConsoleTask::ConsoleScenarioParams& ) const override
    {
        if ( args_.casePath.empty() == args_.casesRoot.empty() )
            return MR::unexpected(
                std::string( "Mode -import-cases requires one of --case <path-to-case.zip> or --cases-root <dir>." ) );
        return {};
    }

    void run( ConsoleTask::ConsoleScenarioContext& ctx ) override
    {
        ctx_ = &ctx;
        if ( !args_.casesRoot.empty() )
        {
            auto listed = ConsoleTask::zipCases( args_.casesRoot );
            if ( !listed )
                return ctx.fail( listed.error() );
            cases_ = std::move( *listed );
        }
        else
            cases_.push_back( args_.casePath );
        ctx.report().fields["imported"] = Json::Value( Json::arrayValue );
        lastProgress_ = std::chrono::steady_clock::now();
        progressCheck_.start(
            [this]()
            {
                ctx_->mainThread().post( [this]() { checkProgress_(); } );
                return true;
            },
            cProgressCheckPeriodMs );
        importNext_();
    }
private:
    void checkProgress_()
    {
        if ( done_ || std::chrono::steady_clock::now() - lastProgress_ <= cCaseTimeout )
            return;
        end_();
        ctx_->failOnHungWork( fmt::format( "no progress in {} min at {}", cCaseTimeout.count(), current_ ) );
    }

    void end_()
    {
        done_ = true;
        progressCheck_.stop();
    }

    void importNext_()
    {
        if ( done_ )
            return;
        if ( next_ >= cases_.size() )
        {
            Logs::info( "Import cases: OK={} SKIP={} FAIL={} (of {})", ok_, skipped_, failed_, cases_.size() );
            end_();
            if ( failed_ > 0 )
                return ctx_->fail( fmt::format( "{} of {} cases failed", failed_, cases_.size() ) );
            return ctx_->succeed( {} );
        }
        const auto casePath = cases_[next_++];
        current_ = PathUtils::pathToString( casePath.filename() );
        lastProgress_ = std::chrono::steady_clock::now();
        Logs::info( "Import cases: ({}/{}) {}", next_, cases_.size(), current_ );
        if ( auto opened = ConsoleTask::openCaseSync( casePath ); !opened )
            return finishCase_( MR::unexpected( "open failed: " + opened.error() ) );
        if ( DataModel::isCaseLocked() )
            return finishCase_( std::string{} );
        // worker reads its own copy of card, object of scene, which clone() makes
        const auto metadata =
            std::dynamic_pointer_cast<DataModel::CaseMetadata>( DataModel::Case::instance().getCaseMetadata().clone() );
        Threading::runInBackground(
            ctx_->mainThread(), [metadata]() { return WebServices::createCase( *metadata ); },
            [this]( const MR::Expected<WebServices::CaseDataResult>& created ) { uploadCase_( created ); } );
    }

    // Main thread: record is made - case becomes it and is uploaded, on worker
    void uploadCase_( const MR::Expected<WebServices::CaseDataResult>& created )
    {
        if ( !created )
            return finishCase_( MR::unexpected( "createCase failed: " + created.error() ) );
        if ( done_ )
            return;
        if ( created->code.empty() )
            return finishCase_( MR::unexpected( std::string( "createCase answered no case id" ) ) );
        lastProgress_ = std::chrono::steady_clock::now();
        const std::string cloudId = created->code;
        // in CMS from now on: told before its upload, which may never end
        Logs::info( "Import cases: {} created as CMS case {}, uploading", current_, cloudId );
        auto& report = ctx_->report();
        report.fields["in_flight"]["caseFile"] = current_;
        report.fields["in_flight"]["case_id"] = cloudId;
        report.write( false, "interrupted while uploading " + current_ );
        const std::string inProgress = CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS );
        auto& theCase = DataModel::Case::instance();
        theCase.invalidateCaseFolder();
        theCase.setCaseFileName(
            DataModel::composeCaseFileNameForCMSWithExtension( cloudId, DataModel::CaseFileType::Default ) );
        theCase.setCloudCMSId( cloudId );
        theCase.setCaseStatus( inProgress );
        const bool preview = CaseManagement::isSaveViewerPreviewFileEveryCaseSaving();
        Threading::runInBackground(
            ctx_->mainThread(),
            [preview, cloudId, inProgress]() -> MR::Expected<void>
            {
                // record is made: failed upload leaves it empty IN_PROGRESS, no CMS delete to roll it back
                if ( const auto saved = CaseManagement::saveCaseSync( { .saveViewerPreviewFile = preview } ); !saved )
                    return MR::unexpected( "save/upload of CMS case " + cloudId + " failed: " + saved.error() );
                if ( const auto status = WebServices::setCaseStatus( cloudId, inProgress ); !status )
                    Logs::warn( "Import cases: setCaseStatus failed for {}: {}", cloudId, status.error() );
                return {};
            },
            [this, cloudId]( const MR::Expected<void>& saved )
            {
                if ( !saved )
                    return finishCase_( MR::unexpected( saved.error() ) );
                DataModel::Case::instance().setLastSavedTime( std::chrono::system_clock::now() );
                DataModel::signal()( Event::Type::CaseSaved );
                finishCase_( cloudId );
            } );
    }

    // Main thread: case is closed, counted and reported, next one follows. Empty id - case is locked, skipped
    void finishCase_( const MR::Expected<std::string>& res )
    {
        // run has ended meanwhile: result handed over late changes nothing
        if ( done_ )
            return;
        CaseManagement::closeCase( true );
        auto& report = ctx_->report();
        report.fields.removeMember( "in_flight" );
        if ( !res )
        {
            ++failed_;
            Logs::error( "Import cases: FAIL {}: {}", current_, res.error() );
        }
        else if ( res->empty() )
        {
            ++skipped_;
            Logs::warn( "Import cases: SKIP {} (case is locked)", current_ );
        }
        else
        {
            ++ok_;
            Logs::info( "Import cases: {} imported as CMS case {}", current_, *res );
            Json::Value entry( Json::objectValue );
            entry["caseFile"] = current_;
            entry["case_id"] = *res;
            report.fields["imported"].append( std::move( entry ) );
        }
        report.fields["cases"]["ok"] = Json::UInt64( ok_ );
        report.fields["cases"]["skipped"] = Json::UInt64( skipped_ );
        report.fields["cases"]["failed"] = Json::UInt64( failed_ );
        // after each case: run that hangs or dies still tells which cases it created
        report.write( false, "interrupted after " + current_ );
        lastProgress_ = std::chrono::steady_clock::now();
        ctx_->mainThread().post( [this]() { importNext_(); } );
    }

    ConsoleTask::ConsoleScenarioContext* ctx_ = nullptr;
    std::vector<std::filesystem::path> cases_;
    size_t next_ = 0;
    size_t ok_ = 0;
    size_t skipped_ = 0;
    size_t failed_ = 0;
    std::string current_;
    std::chrono::steady_clock::time_point lastProgress_;
    bool done_ = false;
    // last: stopped before members its callback reaches go
    Utils::Platform::TaskLoopTimer progressCheck_;
};

} // namespace

namespace ConsoleTask
{

std::unique_ptr<IConsoleScenario> makeImportCasesScenario()
{
    return std::make_unique<ImportCasesScenario>();
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
