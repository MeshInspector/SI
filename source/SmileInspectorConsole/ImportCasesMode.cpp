#include "ImportCasesMode.h"

#include "CaseConsoleOps.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"

#include <chrono>
#include <functional>
#include <optional>

namespace SmileInspectorConsole
{

// Signs in, then each case into the CMS of the account: one loop, as the application runs. A case goes in steps -
// open on the main thread, the record and the upload on a worker, as the application's main thread may not wait for
// them - so that what workers hand to the main thread runs between them; ids of created cases and counts go to report
RunResult importCases( Args& args )
{
    // as --run, which the application ends with on such a refusal
    constexpr int cAuthorizationFailed = 3;
    // a case that shows no progress for so long ends the run: an upload that hangs would hold it forever
    constexpr auto cCaseTimeout = std::chrono::minutes( 10 );
    std::vector<std::filesystem::path> cases;
    if ( !args.casesRoot.empty() )
    {
        auto listed = zipCases( args.casesRoot );
        if ( !listed )
            return failure( listed.error() );
        cases = std::move( *listed );
    }
    else
        cases.push_back( args.casePath );

    ConsoleTask::Loop loop;
    const auto& mainThread = loop.mainThread();
    // set: the run has ended, with it
    std::optional<RunResult> result;
    size_t next = 0, ok = 0, skipped = 0, failed = 0;
    bool importing = false;
    std::string current;
    auto lastProgress = std::chrono::steady_clock::now();
    auto& imported = args.report.fields["imported"];
    imported = Json::Value( Json::arrayValue );

    std::function<void()> importNext;
    // main thread: the case is closed, counted and reported, the next one follows
    const auto finishCase = [&]( const MR::Expected<std::string>& res )
    {
        // the run has ended meanwhile: a result handed over late changes nothing
        if ( result )
            return;
        CaseManagement::closeCase( true );
        args.report.fields.removeMember( "in_flight" );
        if ( !res )
        {
            ++failed;
            Logs::error( "Import cases: FAIL {}: {}", current, res.error() );
        }
        else if ( res->empty() )
        {
            ++skipped;
            Logs::warn( "Import cases: SKIP {} (case is locked)", current );
        }
        else
        {
            ++ok;
            Logs::info( "Import cases: {} imported as CMS case {}", current, *res );
            Json::Value entry( Json::objectValue );
            entry["caseFile"] = current;
            entry["case_id"] = *res;
            imported.append( std::move( entry ) );
        }
        args.report.fields["cases"]["ok"] = Json::UInt64( ok );
        args.report.fields["cases"]["skipped"] = Json::UInt64( skipped );
        args.report.fields["cases"]["failed"] = Json::UInt64( failed );
        // after each case: a run that hangs or dies still tells which cases it created
        args.report.write( false, "interrupted after " + current );
        lastProgress = std::chrono::steady_clock::now();
        mainThread.post( importNext );
    };
    // main thread: the record is made - the case becomes it and is uploaded, on a worker
    const auto uploadCase = [&]( const MR::Expected<WebServices::CaseDataResult>& created )
    {
        if ( !created )
            return finishCase( MR::unexpected( "createCase failed: " + created.error() ) );
        if ( result )
            return;
        if ( created->code.empty() )
            return finishCase( MR::unexpected( "createCase answered no case id" ) );
        lastProgress = std::chrono::steady_clock::now();
        const std::string cloudId = created->code;
        // in the CMS from now on: told before its upload, which may never end
        Logs::info( "Import cases: {} created as CMS case {}, uploading", current, cloudId );
        args.report.fields["in_flight"]["caseFile"] = current;
        args.report.fields["in_flight"]["case_id"] = cloudId;
        args.report.write( false, "interrupted while uploading " + current );
        const std::string inProgress = CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS );
        auto& theCase = DataModel::Case::instance();
        theCase.invalidateCaseFolder();
        theCase.setCaseFileName(
            DataModel::composeCaseFileNameForCMSWithExtension( cloudId, DataModel::CaseFileType::Default ) );
        theCase.setCloudCMSId( cloudId );
        theCase.setCaseStatus( inProgress );
        const bool preview = CaseManagement::isSaveViewerPreviewFileEveryCaseSaving();
        Threading::runInBackground(
            mainThread,
            [preview, cloudId, inProgress]() -> MR::Expected<void>
            {
                // the record is made: a failed upload leaves it empty IN_PROGRESS, no CMS delete to roll it back
                if ( const auto saved = CaseManagement::saveCaseSync( { .saveViewerPreviewFile = preview } ); !saved )
                    return MR::unexpected( "save/upload of CMS case " + cloudId + " failed: " + saved.error() );
                if ( const auto status = WebServices::setCaseStatus( cloudId, inProgress ); !status )
                    Logs::warn( "Import cases: setCaseStatus failed for {}: {}", cloudId, status.error() );
                return {};
            },
            [&, cloudId]( const MR::Expected<void>& saved )
            {
                if ( !saved )
                    return finishCase( MR::unexpected( saved.error() ) );
                DataModel::Case::instance().setLastSavedTime( std::chrono::system_clock::now() );
                DataModel::signal()( Event::Type::CaseSaved );
                finishCase( cloudId );
            } );
    };
    importNext = [&]()
    {
        if ( result )
            return;
        if ( next >= cases.size() )
        {
            Logs::info( "Import cases: OK={} SKIP={} FAIL={} (of {})", ok, skipped, failed, cases.size() );
            result =
                failed > 0 ? RunResult{ 1, fmt::format( "{} of {} cases failed", failed, cases.size() ) } : RunResult{};
            return;
        }
        const auto casePath = cases[next++];
        current = PathUtils::pathToString( casePath.filename() );
        lastProgress = std::chrono::steady_clock::now();
        Logs::info( "Import cases: ({}/{}) {}", next, cases.size(), current );
        if ( auto opened = openCaseSync( casePath ); !opened )
            return finishCase( MR::unexpected( "open failed: " + opened.error() ) );
        if ( DataModel::isCaseLocked() )
            return finishCase( std::string{} );
        // the worker reads its own copy of the card, an object of the scene, which clone() makes
        const auto metadata =
            std::dynamic_pointer_cast<DataModel::CaseMetadata>( DataModel::Case::instance().getCaseMetadata().clone() );
        Threading::runInBackground(
            mainThread, [metadata]() { return WebServices::createCase( *metadata ); }, uploadCase );
    };

    const auto onRequiredFailed = [&]( const std::string& error )
    {
        // the configuration was applied once the import started: a late failure of a file ends nothing
        if ( !result && !importing )
            result = RunResult{ 1, "the configuration of the account could not be fetched: " + error };
    };
    ConsoleTask::startSignInWithConfiguration( args.session, loop, onRequiredFailed );
    // as the start of the application: the work begins once the account's configuration is applied
    const auto waitStart = std::chrono::steady_clock::now();
    Application::whenInitialized(
        mainThread,
        [&]()
        {
            if ( result )
                return;
            Logs::info( "Signed in, configuration of the account applied" );
            importing = true;
            importNext();
        },
        [&]()
        {
            constexpr auto cInitTimeout = std::chrono::minutes( 5 );
            const bool authorized = WebServices::WebAuthorization::instance().isAuthorized();
            if ( const auto refused = ConsoleTask::signInRefusedReason(); !refused.empty() )
                result = RunResult{ cAuthorizationFailed, "authorization failed: " + refused };
            else if ( std::chrono::steady_clock::now() - waitStart > cInitTimeout )
                result = RunResult{
                    authorized ? 1 : cAuthorizationFailed,
                    fmt::format(
                        "the configuration of the account did not come in {} min{}", cInitTimeout.count(),
                        authorized ? "" : ", no session was obtained" ) };
            return !result;
        },
        // the configuration may come from the cache before the rights of the account: the work waits for both
        []()
        {
            return !WebServices::isWebAuthorizationEnabled() ||
                WebServices::WebAuthorization::instance().isAuthorized();
        } );
    (void)loop.runUntil(
        [&]()
        {
            if ( !result && importing && std::chrono::steady_clock::now() - lastProgress > cCaseTimeout )
                result = RunResult{
                    .code = 1,
                    .message = fmt::format( "no progress in {} min at {}", cCaseTimeout.count(), current ),
                    .abandonWork = true };
            return result.has_value();
        } );
    // the work that hangs would be waited for forever: the process ends without it
    if ( !result->abandonWork )
        ConsoleTask::stopBackground( loop );
    if ( result->code != 0 )
        Logs::error( "{}", result->message );
    return *result;
}

} // namespace SmileInspectorConsole
