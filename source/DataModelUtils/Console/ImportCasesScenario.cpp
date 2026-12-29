// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "ConsoleScenario.h"

#include "DataModelUtils/MainThread.h"

#include "Utils/TaskLoopTimer.h"

#include <chrono>

namespace
{

// case that shows no progress for so long ends run: upload that hangs would hold it forever
constexpr auto cCaseTimeout = std::chrono::minutes( 10 );
constexpr int cProgressCheckPeriodMs = 10000;

// Each case into CMS of account run signed in to; report names case being uploaded, and those done, as it goes
class ImportCasesScenario : public ConsoleTask::IConsoleScenario
{
public:
    std::string name() const override { return "import-cases"; }

    ConsoleTask::RunSettings settings() const override
    {
        return { .storesCase = true, .createCmsCase = true, .uploadResult = true };
    }

    MR::Expected<void> validate( const ConsoleTask::ConsoleScenarioParams& params ) const override
    {
        if ( !params.settings.createCmsCase || !params.settings.uploadResult )
            return MR::unexpected(
                std::string( "import-cases puts cases into CMS: create_cms_case and upload_result cannot be false." ) );
        return {};
    }

    void run( ConsoleTask::ConsoleScenarioContext& ctx ) override
    {
        ctx_ = &ctx;
        ctx.report().fields["imported"] = Json::Value( Json::arrayValue );
        lastProgress_ = std::chrono::steady_clock::now();
        progressCheck_.start(
            [this]()
            {
                Threading::MainThread::post( [this]() { checkProgress_(); } );
                return true;
            },
            cProgressCheckPeriodMs );
        ConsoleTask::runOverCases(
            ctx,
            [this](
                const ConsoleTask::CaseSource& source, const MR::Expected<void>& opened,
                std::function<void( ConsoleTask::CaseResult )> caseDone )
            { importCase_( source, opened, std::move( caseDone ) ); },
            [this]( const ConsoleTask::CaseTally& tally ) { endImport_( tally ); } );
    }
private:
    void endImport_( const ConsoleTask::CaseTally& tally )
    {
        if ( done_ )
            return;
        const size_t total = tally.ok + tally.skipped + tally.failed;
        Logs::info( "Import cases: OK={} SKIP={} FAIL={} (of {})", tally.ok, tally.skipped, tally.failed, total );
        end_();
        if ( const auto result = ConsoleTask::resultOfCases( tally, ConsoleTask::AllSkipped::Succeeds ); !result )
            ctx_->fail( result.error() );
        else
            ctx_->succeed( {} );
    }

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

    // Main thread: record of case opened by context is made in CMS
    void importCase_(
        const ConsoleTask::CaseSource& source, const MR::Expected<void>& opened,
        std::function<void( ConsoleTask::CaseResult )> caseDone )
    {
        if ( done_ )
            return;
        caseDone_ = std::move( caseDone );
        current_ = source.file.empty() ? source.name() : PathUtils::pathToString( source.file.filename() );
        lastProgress_ = std::chrono::steady_clock::now();
        if ( !opened )
            return finishCase_( MR::unexpected( "open failed: " + opened.error() ) );
        if ( source.cmsId.empty() && DataModel::isCaseLocked() )
            return finishCase_( std::string{} );
        ctx_->createCaseInCms( [this]( const MR::Expected<void>& created ) { uploadCase_( created ); } );
    }

    // Main thread: record is made - case is saved into it
    void uploadCase_( const MR::Expected<void>& created )
    {
        if ( done_ )
            return;
        if ( !created )
            return finishCase_( MR::unexpected( created.error() ) );
        lastProgress_ = std::chrono::steady_clock::now();
        const std::string cloudId = DataModel::Case::instance().getCloudCMSId();
        // in CMS from now on: told before its upload, which may never end
        Logs::info( "Import cases: {} is CMS case {}, uploading", current_, cloudId );
        auto& report = ctx_->report();
        report.fields["in_flight"]["caseFile"] = current_;
        report.fields["in_flight"]["case_id"] = cloudId;
        report.write( false, "interrupted while uploading " + current_ );
        // record is made: failed upload leaves it empty, no CMS delete to roll it back
        ctx_->storeResult(
            [this, cloudId]( const MR::Expected<void>& stored )
            {
                if ( !stored )
                    return finishCase_(
                        MR::unexpected( "save/upload of CMS case " + cloudId + " failed: " + stored.error() ) );
                finishCase_( cloudId );
            } );
    }

    // Main thread: case is counted and reported, runOverCases closes it and takes next. Empty id - case is locked,
    // skipped
    void finishCase_( const MR::Expected<std::string>& res )
    {
        // run has ended meanwhile: result handed over late changes nothing
        if ( done_ )
            return;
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
        const ConsoleTask::CaseResult result = !res
            ? ConsoleTask::CaseResult( ConsoleTask::CaseOutcome::Failed, res.error() )
            : res->empty() ? ConsoleTask::CaseResult( ConsoleTask::CaseOutcome::Skipped, "case is locked" )
                           : ConsoleTask::CaseResult();
        auto caseDone = std::move( caseDone_ );
        caseDone_ = {};
        caseDone( result );
    }

    ConsoleTask::ConsoleScenarioContext* ctx_ = nullptr;
    // of case being imported: runOverCases goes on once it is called
    std::function<void( ConsoleTask::CaseResult )> caseDone_;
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
