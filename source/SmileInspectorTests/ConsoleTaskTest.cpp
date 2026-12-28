#include "TestMainLoop.h"

#include "DataModelUtils/Console/ConsoleRun.h"
#include "DataModelUtils/Console/ConsoleScenario.h"
#include "DataModelUtils/Console/ConsoleTask.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "Utils/PathUtils.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{

// scenario that only reads cases, one whose files may go to CMS, one that stores cases, one that makes them of scans,
// workflow
const ConsoleTask::RunSettings cReads{};
const ConsoleTask::RunSettings cUploads{ .uploadsFiles = true };
const ConsoleTask::RunSettings cStores{ .storesCase = true };
const ConsoleTask::RunSettings cTakesNew{ .open = ConsoleTask::OpenStatus::New, .storesCase = true };
const ConsoleTask::RunSettings cWorkflow{
    .storesCase = true, .runsWorkflow = true, .lockCases = true, .caseStatus = CaseManagement::CaseStatus::DONE };

// what parse of flags fills: session, and one option of its own beside it
struct SessionArgs
{
    WebServices::StartupSession session;
    std::string caseName;
};

std::vector<ConsoleTask::Option<SessionArgs>> sOptions()
{
    return ConsoleTask::withSessionOptions<SessionArgs>( {
        { .flag = "--case-name",
          .key = "case_name",
          .text =
              []( SessionArgs& args, const std::string& value )
          {
              args.caseName = value;
              return std::string{};
          } },
    } );
}

// every argument of @p argv taken by options; error of first that is not
std::string sTakeAll( std::vector<std::string> argv, SessionArgs& args )
{
    std::vector<char*> pointers;
    for ( auto& arg : argv )
        pointers.push_back( arg.data() );
    const auto options = sOptions();
    const int argc = int( pointers.size() );
    for ( int i = 0; i < argc; ++i )
    {
        const auto taken = ConsoleTask::takeOption( argc, pointers.data(), i, options, args );
        if ( !taken )
            return taken.error();
        if ( !*taken )
            return "not an option: " + argv[i];
    }
    return {};
}

// what withCaseOptions fills
struct CaseArgs
{
    std::filesystem::path casePath;
    std::filesystem::path casesRoot;
    std::string caseId;
    std::vector<std::string> caseIds;
    std::optional<bool> lockCase;
};

// error of first argument of @p argv withCaseOptions does not take
std::string sTakeCaseArgs( std::vector<std::string> argv, CaseArgs& args )
{
    std::vector<char*> pointers;
    for ( auto& arg : argv )
        pointers.push_back( arg.data() );
    const auto options = ConsoleTask::withCaseOptions<CaseArgs>( {} );
    const int argc = int( pointers.size() );
    for ( int i = 0; i < argc; ++i )
    {
        const auto taken = ConsoleTask::takeOption( argc, pointers.data(), i, options, args );
        if ( !taken )
            return taken.error();
        if ( !*taken )
            return "not an option: " + argv[i];
    }
    return {};
}

// request of registered fast-forward from one scan, valid unless test spoils it
ConsoleTask::RunRequest sFastForwardRequest()
{
    static const bool registered = []()
    {
        ConsoleTask::registerConsoleScenario( ConsoleTask::makeFastForwardScenario() );
        return true;
    }();
    (void)registered;
    ConsoleTask::RunRequest request;
    request.scenario = "fast-forward";
    request.scans.upper = "upper.stl";
    request.params.outputDirectory = "output";
    return request;
}

// Scenario that only declares its settings: rules of keys are common to every scenario
class SettingsScenario : public ConsoleTask::IConsoleScenario
{
public:
    SettingsScenario( std::string name, const ConsoleTask::RunSettings& settings )
      : name_( std::move( name ) ), settings_( settings )
    {}

    std::string name() const override { return name_; }

    ConsoleTask::RunSettings settings() const override { return settings_; }

    void run( ConsoleTask::ConsoleScenarioContext& ) override {}
private:
    std::string name_;
    ConsoleTask::RunSettings settings_;
};

// request of registered scenario with @p settings
ConsoleTask::RunRequest sCasesRequest( const std::string& name, const ConsoleTask::RunSettings& settings )
{
    if ( !ConsoleTask::findConsoleScenario( name ) )
        ConsoleTask::registerConsoleScenario( std::make_unique<SettingsScenario>( name, settings ) );
    ConsoleTask::RunRequest request;
    request.scenario = name;
    return request;
}

// error of checkRunRequest, empty if request is valid
std::string sCheckError( ConsoleTask::RunRequest& request )
{
    const auto checked = ConsoleTask::checkRunRequest( request );
    return checked ? std::string{} : checked.error();
}

// request read from task with @p keys over @p request of its scenario, or its error
MR::Expected<ConsoleTask::RunRequest> sReadTask(
    const std::filesystem::path& folder, const ConsoleTask::RunRequest& request, const std::string& keys )
{
    ConsoleTask::RunArgs args;
    args.request = request;
    args.taskPath = folder / "task.json";
    std::ofstream( args.taskPath ) << "{ " << keys << " }";
    if ( const auto read = ConsoleTask::finishRunArgs( args, {} ); !read )
        return MR::unexpected( read.error() );
    return args.request;
}

// request read from task of test-reads
MR::Expected<ConsoleTask::RunRequest> sReadScansTask( const std::filesystem::path& folder, const std::string& keys )
{
    return sReadTask( folder, sCasesRequest( "test-reads", cReads ), keys );
}

// Context without case: opening answers what @p answers say for name of case, storing succeeds
class LoopContext : public ConsoleTask::ConsoleScenarioContext
{
public:
    using Answers = std::map<std::string, MR::Expected<ConsoleTask::CaseOpening>>;

    LoopContext( const std::vector<std::string>& ids, Answers answers ) : answers_( std::move( answers ) )
    {
        for ( const auto& id : ids )
            params_.cases.push_back( { .cmsId = id } );
    }

    const ConsoleTask::ConsoleScenarioParams& params() const override { return params_; }

    void openCase(
        const ConsoleTask::CaseSource& source,
        std::function<void( MR::Expected<ConsoleTask::CaseOpening> )> onDone ) override
    {
        steps.push_back( "open " + source.name() );
        const auto answer = answers_.find( source.name() );
        onDone(
            answer == answers_.end() ? MR::Expected<ConsoleTask::CaseOpening>( ConsoleTask::CaseOpening{} )
                                     : answer->second );
    }

    void prepareCase( std::function<void( MR::Expected<void> )> onDone ) override { onDone( {} ); }

    void createCaseInCms( std::function<void( MR::Expected<void> )> onDone ) override { onDone( {} ); }

    void storeResult( std::function<void( MR::Expected<void> )> onDone ) override
    {
        steps.push_back( "store" );
        onDone( {} );
    }

    void uploadFiles(
        const std::vector<std::filesystem::path>&, const std::filesystem::path&,
        std::function<void( MR::Expected<void> )> onDone ) override
    {
        onDone( {} );
    }

    void closeCase( std::function<void()> onDone ) override
    {
        steps.push_back( "close" );
        onDone();
    }

    void runFastForwardUntil( WorkflowType, std::function<void( MR::Expected<void> )> onDone ) override
    {
        onDone( {} );
    }

    void afterHostSettles( std::function<void()> next ) override { next(); }

    ConsoleTask::Report& report() override { return report_; }

    void succeed( const std::string& ) override {}
    void fail( const std::string& ) override {}
    void failOnHungWork( const std::string& ) override {}

    std::vector<std::string> steps;
private:
    ConsoleTask::ConsoleScenarioParams params_;
    Answers answers_;
    ConsoleTask::Report report_;
};

// what workOnCases ends with; work fails on case named "bad work", run is told to stop in work on one named "stop"
MR::Expected<void> sWorkOnCases( LoopContext& ctx )
{
    std::optional<MR::Expected<void>> ended;
    ConsoleTask::workOnCases(
        ctx, {},
        [&ctx]( const ConsoleTask::CaseSource& source, const std::function<void( MR::Expected<void> )>& done )
        {
            ctx.steps.push_back( "work" );
            if ( source.name() == "stop" )
                ConsoleTask::stopAfterCase();
            done(
                source.name() == "bad work" ? MR::Expected<void>( MR::unexpected( std::string( "work failed" ) ) )
                                            : MR::Expected<void>{} );
        },
        [&ended]( const MR::Expected<void>& result ) { ended = result; } );
    for ( int i = 0; i < 100 && !ended; ++i )
        testMainLoop()->drain( std::chrono::milliseconds( 1 ) );
    return ended ? *ended : MR::Expected<void>( MR::unexpected( std::string( "did not end" ) ) );
}

} // namespace

TEST( SmileInspectorTests_ConsoleTask, NoSessionIsValid )
{
    EXPECT_TRUE( ConsoleTask::checkSession( {} ).has_value() );
}

TEST( SmileInspectorTests_ConsoleTask, RefreshTokenWithEmailIsValid )
{
    EXPECT_TRUE( ConsoleTask::checkSession( { .email = "user@example.com", .refreshToken = "token" } ).has_value() );
}

TEST( SmileInspectorTests_ConsoleTask, AccessOrServiceTokenAloneIsValid )
{
    EXPECT_TRUE( ConsoleTask::checkSession( { .accessToken = "token" } ).has_value() );
    EXPECT_TRUE( ConsoleTask::checkSession( { .serviceToken = "token" } ).has_value() );
}

TEST( SmileInspectorTests_ConsoleTask, RefreshTokenWithoutEmailIsRefused )
{
    const auto checked = ConsoleTask::checkSession( { .refreshToken = "token" } );
    ASSERT_FALSE( checked.has_value() );
    EXPECT_EQ( checked.error(), "--refresh-token also requires --email." );
}

TEST( SmileInspectorTests_ConsoleTask, EmailWithoutRefreshTokenIsRefused )
{
    const auto checked = ConsoleTask::checkSession( { .email = "user@example.com" } );
    ASSERT_FALSE( checked.has_value() );
    EXPECT_EQ( checked.error(), "--email also requires --refresh-token." );
}

TEST( SmileInspectorTests_ConsoleTask, SessionFlagsFillSessionBesideOwnOptions )
{
    SessionArgs args;
    const auto error = sTakeAll(
        { "--email", "user@example.com", "--refresh-token=refresh", "--accessToken", "access", "--service-token",
          "service", "--case-name", "case" },
        args );
    EXPECT_EQ( error, "" );
    EXPECT_EQ( args.session.email, "user@example.com" );
    EXPECT_EQ( args.session.refreshToken, "refresh" );
    EXPECT_EQ( args.session.accessToken, "access" );
    EXPECT_EQ( args.session.serviceToken, "service" );
    EXPECT_EQ( args.caseName, "case" );
}

TEST( SmileInspectorTests_ConsoleTask, SessionFlagsAreNeverReadFromTask )
{
    for ( const auto& option : sOptions() )
        if ( std::string( option.flag ) != "--case-name" )
            EXPECT_TRUE( option.flagOnly ) << option.flag;
}

TEST( SmileInspectorTests_ConsoleTask, ExitCodesKeepTheirNumbers )
{
    // callers outside read numbers, not names
    EXPECT_EQ( int( ConsoleTask::ExitCode::Success ), 0 );
    EXPECT_EQ( int( ConsoleTask::ExitCode::Failure ), 1 );
    EXPECT_EQ( int( ConsoleTask::ExitCode::WrongArguments ), 2 );
    EXPECT_EQ( int( ConsoleTask::ExitCode::AuthorizationFailed ), 3 );
    EXPECT_EQ( int( ConsoleTask::ExitCode::NotCompleted ), 4 );
}

TEST( SmileInspectorTests_ConsoleTask, RunRequestWithoutScenarioIsRefused )
{
    ConsoleTask::RunRequest request;
    const auto checked = ConsoleTask::checkRunRequest( request );
    ASSERT_FALSE( checked.has_value() );
    EXPECT_TRUE( checked.error().starts_with( "no scenario to run" ) ) << checked.error();
}

TEST( SmileInspectorTests_ConsoleTask, ScenarioApplicationDoesNotRunIsRefused )
{
    auto request = sFastForwardRequest();
    request.scenario = "no-such-scenario";
    const auto checked = ConsoleTask::checkRunRequest( request );
    ASSERT_FALSE( checked.has_value() );
    // callers look for this prefix
    EXPECT_TRUE( checked.error().starts_with( "Unknown scenario 'no-such-scenario'" ) ) << checked.error();
    EXPECT_NE( checked.error().find( "fast-forward" ), std::string::npos ) << checked.error();
}

TEST( SmileInspectorTests_ConsoleTask, UnknownStopAfterIsRefused )
{
    auto request = sFastForwardRequest();
    request.stopAfter = "NoSuchStep";
    const auto checked = ConsoleTask::checkRunRequest( request );
    ASSERT_FALSE( checked.has_value() );
    EXPECT_TRUE( checked.error().starts_with( "unknown stop_after step 'NoSuchStep'" ) ) << checked.error();
}

TEST( SmileInspectorTests_ConsoleTask, RunRequestWithHalfSessionIsRefused )
{
    auto request = sFastForwardRequest();
    request.session.email = "user@example.com";
    const auto checked = ConsoleTask::checkRunRequest( request );
    ASSERT_FALSE( checked.has_value() );
    EXPECT_EQ( checked.error(), "--email also requires --refresh-token." );
}

TEST( SmileInspectorTests_ConsoleTask, ValidRunRequestGetsItsStopAfter )
{
    auto request = sFastForwardRequest();
    request.stopAfter = "MatchTeeth";
    const auto checked = ConsoleTask::checkRunRequest( request );
    ASSERT_TRUE( checked.has_value() ) << checked.error();
    EXPECT_EQ( request.params.stopAfter, WorkflowType::MatchTeeth );
}

TEST( SmileInspectorTests_ConsoleTask, WorkflowSetsDoneUnlessStatusIsGiven )
{
    auto request = sFastForwardRequest();
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_EQ( request.params.settings.caseStatus, CaseManagement::CaseStatus::DONE );

    request = sCasesRequest( "test-stores", cStores );
    request.casePath = "case.zip";
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_FALSE( request.params.settings.caseStatus.has_value() );
}

TEST( SmileInspectorTests_ConsoleTask, StatusOfResult )
{
    // given one is set whatever case had
    EXPECT_EQ( ConsoleTask::resultStatus( CaseManagement::CaseStatus::DONE, "NEW" ), CaseManagement::CaseStatus::DONE );
    EXPECT_EQ(
        ConsoleTask::resultStatus( CaseManagement::CaseStatus::IN_PROGRESS, "DONE" ),
        CaseManagement::CaseStatus::IN_PROGRESS );
    // not given: saved case keeps its own
    EXPECT_EQ( ConsoleTask::resultStatus( {}, "DONE" ), CaseManagement::CaseStatus::DONE );
    EXPECT_EQ( ConsoleTask::resultStatus( {}, "IN_PROGRESS" ), CaseManagement::CaseStatus::IN_PROGRESS );
    // NEW one, one created by run and one of unknown status have work ahead
    EXPECT_EQ( ConsoleTask::resultStatus( {}, "NEW" ), CaseManagement::CaseStatus::IN_PROGRESS );
    EXPECT_EQ( ConsoleTask::resultStatus( {}, {} ), CaseManagement::CaseStatus::IN_PROGRESS );
    EXPECT_EQ( ConsoleTask::resultStatus( {}, "SOMETHING" ), CaseManagement::CaseStatus::IN_PROGRESS );
}

TEST( SmileInspectorTests_ConsoleTask, CaseOfCmsIsTakenByStatus )
{
    for ( const std::string status : { "NEW", "IN_PROGRESS", "DONE", "SOMETHING" } )
    {
        EXPECT_EQ( ConsoleTask::skipReason( ConsoleTask::OpenStatus::Any, status ), "" ) << status;
        EXPECT_EQ( ConsoleTask::skipReason( ConsoleTask::OpenStatus::New, status ).empty(), status == "NEW" ) << status;
        EXPECT_EQ(
            ConsoleTask::skipReason( ConsoleTask::OpenStatus::InProgress, status ).empty(), status == "IN_PROGRESS" )
            << status;
        EXPECT_EQ( ConsoleTask::skipReason( ConsoleTask::OpenStatus::Done, status ).empty(), status == "DONE" )
            << status;
    }
    // no status in card: case was never saved
    EXPECT_EQ( ConsoleTask::skipReason( ConsoleTask::OpenStatus::New, {} ), "" );
    EXPECT_EQ( ConsoleTask::skipReason( ConsoleTask::OpenStatus::Done, {} ), "status NEW, DONE is taken" );
    EXPECT_EQ( ConsoleTask::skipReason( ConsoleTask::OpenStatus::New, "DONE" ), "status DONE, NEW is taken" );
}

TEST( SmileInspectorTests_ConsoleTask, CaseStatusInProgressIsTaken )
{
    auto request = sFastForwardRequest();
    request.caseStatus = "IN_PROGRESS";
    const auto checked = ConsoleTask::checkRunRequest( request );
    ASSERT_TRUE( checked.has_value() ) << checked.error();
    EXPECT_EQ( request.params.settings.caseStatus, CaseManagement::CaseStatus::IN_PROGRESS );
}

TEST( SmileInspectorTests_ConsoleTask, CaseStatusNewOrUnknownIsRefused )
{
    for ( const std::string name : { "NEW", "UNKNOWN", "Done", "NO_SUCH_STATUS" } )
    {
        auto request = sFastForwardRequest();
        request.caseStatus = name;
        const auto checked = ConsoleTask::checkRunRequest( request );
        ASSERT_FALSE( checked.has_value() ) << name;
        EXPECT_EQ( checked.error(), "unknown case_status '" + name + "'. Statuses: IN_PROGRESS, DONE." );
    }
}

TEST( SmileInspectorTests_ConsoleTask, CaseFlagsFillCaseArgs )
{
    CaseArgs args;
    EXPECT_EQ( sTakeCaseArgs( { "--case-ids", "1, 2", "--case-ids=3", "--lock-case" }, args ), "" );
    EXPECT_EQ( args.caseIds, ( std::vector<std::string>{ "1", "2", "3" } ) );
    EXPECT_EQ( args.lockCase, true );
    EXPECT_EQ( sTakeCaseArgs( { "--case", "a.zip", "--cases-root=cases" }, args ), "" );
    EXPECT_EQ( args.casePath, std::filesystem::path( "a.zip" ) );
    EXPECT_EQ( args.casesRoot, std::filesystem::path( "cases" ) );
    EXPECT_EQ( sTakeCaseArgs( { "--case-id", "7" }, args ), "" );
    EXPECT_EQ( args.caseId, "7" );
}

TEST( SmileInspectorTests_ConsoleTask, EmptyCaseIdIsRefused )
{
    CaseArgs args;
    EXPECT_EQ( sTakeCaseArgs( { "--case-ids", "1,,2" }, args ), "empty case id in '1,,2'" );
    EXPECT_EQ( sTakeCaseArgs( { "--case-id=" }, args ), "empty case id" );
}

TEST( SmileInspectorTests_ConsoleTask, CaseIdAndCaseIdsTogetherAreRefused )
{
    const auto ids = ConsoleTask::cmsCaseIds( "1", { "2" }, false );
    ASSERT_FALSE( ids.has_value() );
    EXPECT_EQ( ids.error(), "give case_id or case_ids, not both." );
}

TEST( SmileInspectorTests_ConsoleTask, CmsCaseWithoutSignInIsRefused )
{
    EXPECT_FALSE( ConsoleTask::cmsCaseIds( "1", {}, true ).has_value() );
    EXPECT_TRUE( ConsoleTask::cmsCaseIds( "", {}, true ).has_value() );
}

TEST( SmileInspectorTests_ConsoleTask, EveryScenarioTakesAnyInput )
{
    const auto root = std::filesystem::temp_directory_path();
    for ( const auto& [name, settings] :
          { std::pair{ "test-reads", cReads }, std::pair{ "test-stores", cStores },
            std::pair{ "test-workflow", cWorkflow } } )
    {
        auto request = sCasesRequest( name, settings );
        request.params.outputDirectory = "output";
        const auto empty = request;
        request.casePath = "a.zip";
        EXPECT_EQ( sCheckError( request ), "" ) << name;
        request = empty;
        request.casesRoot = root;
        EXPECT_EQ( sCheckError( request ), "" ) << name;
        request = empty;
        request.caseId = "7";
        EXPECT_EQ( sCheckError( request ), "" ) << name;
        request = empty;
        request.caseIds = { "1", "2" };
        EXPECT_EQ( sCheckError( request ), "" ) << name;
        EXPECT_EQ( request.params.cases.size(), 2u ) << name;
        request = empty;
        request.scans.lower = "lower.stl";
        EXPECT_EQ( sCheckError( request ), "" ) << name;
        request = empty;
        request.casePath = "a.zip";
        request.caseIds = { "1", "2" };
        EXPECT_EQ( sCheckError( request ), "" ) << name;
        EXPECT_EQ( request.params.cases.size(), 3u ) << name;
    }
}

TEST( SmileInspectorTests_ConsoleTask, ScenarioOfNewCasesTakesScansAndCasesOfCms )
{
    auto request = sCasesRequest( "test-takes-new", cTakesNew );
    request.params.outputDirectory = "output";
    const auto empty = request;
    EXPECT_EQ(
        sCheckError( request ), "test-takes-new requires a case: give case_id, case_ids or scan_upper / scan_lower." );
    request.scans.upper = "upper.stl";
    EXPECT_EQ( sCheckError( request ), "" );
    request = empty;
    request.caseIds = { "1", "2" };
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_EQ( request.params.settings.open, ConsoleTask::OpenStatus::New );

    // file is case already created, whatever is written in it
    const std::string refused = "test-takes-new takes NEW cases: a case file is a case already created.";
    request = empty;
    request.casePath = "a.zip";
    EXPECT_EQ( sCheckError( request ), refused );
    request = empty;
    request.casesRoot = std::filesystem::temp_directory_path();
    EXPECT_EQ( sCheckError( request ), refused );
    // beside case of CMS it is skipped, as case of other status is
    request.caseId = "7";
    EXPECT_EQ( sCheckError( request ), "" );
    request.uploadResult = true;
    EXPECT_EQ( sCheckError( request ), "" );
}

TEST( SmileInspectorTests_ConsoleTask, ResultNeedsPlace )
{
    // file is saved where it is
    auto request = sCasesRequest( "test-stores", cStores );
    request.casePath = "a.zip";
    EXPECT_EQ( sCheckError( request ), "" );

    const std::string refused = "test-stores: result goes nowhere: give output_directory or upload_result.";
    request = sCasesRequest( "test-stores", cStores );
    request.caseId = "7";
    EXPECT_EQ( sCheckError( request ), refused );
    request.uploadResult = true;
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_TRUE( request.params.settings.uploadResult );
    EXPECT_FALSE( request.params.settings.createCmsCase );

    request = sCasesRequest( "test-stores", cStores );
    request.scans.upper = "upper.stl";
    EXPECT_EQ( sCheckError( request ), refused );
    request.createCmsCase = true;
    EXPECT_EQ( sCheckError( request ), "" );

    // scenario that stores no case has output of its own
    request = sCasesRequest( "test-reads", cReads );
    request.caseId = "7";
    EXPECT_EQ( sCheckError( request ), "" );
}

TEST( SmileInspectorTests_ConsoleTask, ResultGoesToCmsWhereCaseIs )
{
    const std::string refused =
        "test-stores: result goes to CMS, which needs a case there: give case_id or create_cms_case.";
    auto request = sCasesRequest( "test-stores", cStores );
    request.uploadResult = true;
    const auto upload = request;
    request.scans.upper = "upper.stl";
    EXPECT_EQ( sCheckError( request ), refused );
    request.createCmsCase = true;
    EXPECT_EQ( sCheckError( request ), "" );

    request = upload;
    request.casePath = "a.zip";
    EXPECT_EQ( sCheckError( request ), refused );
    request.createCmsCase = true;
    EXPECT_EQ( sCheckError( request ), "" );

    // record without case it is made for
    request.uploadResult = false;
    EXPECT_EQ( sCheckError( request ), "test-stores: case file goes to CMS with its record: give upload_result too." );
}

TEST( SmileInspectorTests_ConsoleTask, CmsWithoutSignInIsRefused )
{
    auto request = sCasesRequest( "test-stores", cStores );
    request.casePath = "a.zip";
    request.createCmsCase = request.uploadResult = true;
    request.noSignIn = true;
    EXPECT_EQ( sCheckError( request ), "--no-sign-in signs in nowhere: result cannot go to the CMS." );
}

TEST( SmileInspectorTests_ConsoleTask, KeysOverrideSettingsOfScenario )
{
    auto request = sCasesRequest( "test-workflow", cWorkflow );
    request.caseId = "7";
    request.uploadResult = true;
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_TRUE( request.params.settings.uploadResult );
    EXPECT_TRUE( request.params.settings.lockCases );
    EXPECT_FALSE( request.params.settings.chargeExport );
    request.chargeExport = true;
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_TRUE( request.params.settings.chargeExport );
}

TEST( SmileInspectorTests_ConsoleTask, NothingIsChargedUnlessAsked )
{
    EXPECT_FALSE( ConsoleTask::makeFastForwardScenario()->settings().chargeExport );
    EXPECT_FALSE( ConsoleTask::makeMatchingServiceScenario()->settings().chargeExport );
    EXPECT_FALSE( ConsoleTask::makeImportCasesScenario()->settings().chargeExport );
}

TEST( SmileInspectorTests_ConsoleTask, ExportDoesNotGoOverItsSource )
{
    const MR::UniqueTemporaryFolder folder;
    const std::filesystem::path root = folder;
    const auto scenario = ConsoleTask::makeExportCasesScenario();
    ConsoleTask::ConsoleScenarioParams params;
    params.cases.push_back( { .file = root / "case.zip" } );
    EXPECT_FALSE( scenario->validate( params ).has_value() );
    params.outputDirectory = root;
    EXPECT_FALSE( scenario->validate( params ).has_value() );
    params.outputDirectory = root / "output";
    EXPECT_TRUE( scenario->validate( params ).has_value() );

    params.cases.clear();
    params.casesRoot = root;
    EXPECT_TRUE( scenario->validate( params ).has_value() );
    params.outputDirectory = root;
    EXPECT_FALSE( scenario->validate( params ).has_value() );
}

TEST( SmileInspectorTests_ConsoleTask, LockCaseWithoutCaseIsRefused )
{
    auto request = sFastForwardRequest();
    request.lockCase = true;
    const auto checked = ConsoleTask::checkRunRequest( request );
    ASSERT_FALSE( checked.has_value() );
    EXPECT_EQ( checked.error(), "lock_case is for a case of the CMS: give case_id." );
}

TEST( SmileInspectorTests_ConsoleTask, NoLockForCaseFileIsAccepted )
{
    auto request = sCasesRequest( "test-reads", cReads );
    request.casePath = "case.zip";
    request.lockCase = false;
    EXPECT_EQ( sCheckError( request ), "" );
}

TEST( SmileInspectorTests_ConsoleTask, FilesAndIdsAreTakenTogether )
{
    auto request = sCasesRequest( "test-reads", cReads );
    EXPECT_EQ(
        sCheckError( request ),
        "test-reads requires a case: give case, cases_root, case_id, case_ids or scan_upper / scan_lower." );
    request.casePath = "a.zip";
    request.casesRoot = "no-such-folder";
    request.caseIds = { "1", "2" };
    EXPECT_EQ( sCheckError( request ), "test-reads: cases_root is not a directory: no-such-folder" );
    // its *.zip are listed when run starts
    const auto root = std::filesystem::temp_directory_path();
    request.casesRoot = root;
    EXPECT_EQ( sCheckError( request ), "" );
    const auto& cases = request.params.cases;
    ASSERT_EQ( cases.size(), 3u );
    EXPECT_EQ( cases[0].file, std::filesystem::path( "a.zip" ) );
    EXPECT_EQ( cases[1].cmsId, "1" );
    EXPECT_EQ( cases[2].cmsId, "2" );
    EXPECT_EQ( request.params.casesRoot, root );
    EXPECT_FALSE( request.params.settings.lockCases );
}

TEST( SmileInspectorTests_ConsoleTask, ReadingScenarioLocksOnlyWhenAsked )
{
    auto request = sCasesRequest( "test-reads", cReads );
    request.caseIds = { "1" };
    request.lockCase = true;
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_TRUE( request.params.settings.lockCases );
}

TEST( SmileInspectorTests_ConsoleTask, ResultInCmsAlwaysLocks )
{
    auto request = sCasesRequest( "test-stores", cStores );
    request.caseId = "7";
    request.uploadResult = true;
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_TRUE( request.params.settings.lockCases );
    request.lockCase = false;
    EXPECT_EQ(
        sCheckError( request ),
        "test-stores: result goes to CMS, its case is always locked: lock_case cannot be false." );

    // nothing is written there: lock is up to caller
    request.uploadResult = false;
    request.params.outputDirectory = "output";
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_FALSE( request.params.settings.lockCases );
}

TEST( SmileInspectorTests_ConsoleTask, FilesOfCaseGoToItsCaseInCms )
{
    const auto uploads = sCasesRequest( "test-uploads", cUploads );
    auto request = uploads;
    request.caseIds = { "7", "8" };
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_FALSE( request.params.settings.uploadResult );
    EXPECT_FALSE( request.params.settings.lockCases );
    request.uploadResult = true;
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_TRUE( request.params.settings.uploadResult );
    EXPECT_TRUE( request.params.settings.lockCases );
    request.lockCase = false;
    EXPECT_EQ(
        sCheckError( request ),
        "test-uploads: result goes to CMS, its case is always locked: lock_case cannot be false." );

    // files have no case there
    const std::string refused = "test-uploads: result goes to CMS, which needs a case there: give case_id or case_ids.";
    request = uploads;
    request.uploadResult = true;
    request.scans.upper = "upper.stl";
    EXPECT_EQ( sCheckError( request ), refused );
    request.scans = {};
    request.casePath = "a.zip";
    EXPECT_EQ( sCheckError( request ), refused );
    request.caseId = "7";
    EXPECT_EQ( sCheckError( request ), refused );
    request.caseId.clear();
    request.noSignIn = true;
    EXPECT_EQ( sCheckError( request ), "--no-sign-in signs in nowhere: result cannot go to the CMS." );
}

TEST( SmileInspectorTests_ConsoleTask, UploadResultIsReadWhereFilesMayGoToCms )
{
    const MR::UniqueTemporaryFolder folder;
    const std::string keys = R"("case_id": "7", "upload_result": true)";
    const auto uploads = sReadTask( folder, sCasesRequest( "test-uploads", cUploads ), keys );
    ASSERT_TRUE( uploads ) << uploads.error();
    EXPECT_TRUE( uploads->params.settings.uploadResult );
    // others name it among unknown keys
    const auto reads = sReadTask( folder, sCasesRequest( "test-reads", cReads ), keys );
    ASSERT_TRUE( reads ) << reads.error();
    EXPECT_FALSE( reads->params.settings.uploadResult );
}

TEST( SmileInspectorTests_ConsoleTask, CaseSourceIsNamedByFileOrId )
{
    EXPECT_EQ( ( ConsoleTask::CaseSource{ .file = "dir/4_Matched.zip" } ).name(), "4_Matched" );
    EXPECT_EQ( ( ConsoleTask::CaseSource{ .cmsId = "0891032867" } ).name(), "0891032867" );
}

TEST( SmileInspectorTests_ConsoleTask, ScansAreCaseOfRun )
{
    auto request = sCasesRequest( "test-reads", cReads );
    request.scans = { .upper = "upper.stl", .lower = "lower.stl", .format = "stl" };
    EXPECT_EQ( sCheckError( request ), "" );
    ASSERT_EQ( request.params.cases.size(), 1u );
    const auto& source = request.params.cases.front();
    EXPECT_TRUE( source.file.empty() );
    EXPECT_TRUE( source.cmsId.empty() );
    EXPECT_EQ( source.scans.upper, std::filesystem::path( "upper.stl" ) );
    EXPECT_EQ( source.scans.lower, std::filesystem::path( "lower.stl" ) );
    EXPECT_EQ( source.scans.format, "stl" );

    request = sCasesRequest( "test-reads", cReads );
    request.scans.lower = "lower.stl";
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_EQ( request.params.cases.size(), 1u );
}

TEST( SmileInspectorTests_ConsoleTask, CaseOfScansIsNamedByRun )
{
    auto request = sCasesRequest( "test-reads", cReads );
    request.scans.upper = "upper.stl";
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_EQ( request.params.cases.front().names.caseName, "" );

    request.params.caseName = "P/1";
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_EQ( request.params.cases.front().names.caseName, "P_1" );

    // file system takes 255 bytes of name, suffixes of files included
    request.params.caseName = std::string( 254, 'a' );
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_EQ( request.params.cases.front().names.caseName, std::string( 150, 'a' ) );
}

TEST( SmileInspectorTests_ConsoleTask, CaseNameIsKeyOfEveryScenario )
{
    const MR::UniqueTemporaryFolder folder;
    // test-reads reads no parameters of workflow
    for ( const std::string keys :
          { R"("caseName": "case 1.1")", R"("case_name": "case 1.1")",
            R"("caseName": "case 1.1", "case_name": "case 1.1")", R"("caseName": "case 1.1", "case_name": "")" } )
    {
        const auto request = sReadScansTask( folder, keys + R"(, "scan_upper": "u.stl")" );
        ASSERT_TRUE( request ) << keys << ": " << request.error();
        EXPECT_EQ( request->params.caseName, "case 1.1" ) << keys;
        ASSERT_EQ( request->params.cases.size(), 1u ) << keys;
        EXPECT_EQ( request->params.cases.front().names.caseName, "case 1.1" ) << keys;
    }
    for ( const std::string key : { "caseName", "case_name" } )
    {
        const auto number = sReadScansTask( folder, "\"" + key + R"(": 7235, "scan_upper": "u.stl")" );
        ASSERT_TRUE( number ) << key << ": " << number.error();
        EXPECT_EQ( number->params.caseName, "7235" ) << key;
    }
    EXPECT_FALSE( sReadScansTask( folder, R"("caseName": true, "scan_upper": "u.stl")" ) );
    const auto different = sReadScansTask( folder, R"("caseName": "a", "case_name": "b", "scan_upper": "u.stl")" );
    ASSERT_FALSE( different );
    EXPECT_EQ( different.error(), "\"caseName\" and \"case_name\" differ: give one of them." );
}

TEST( SmileInspectorTests_ConsoleTask, ScansBesideCaseFilesAreRefused )
{
    auto request = sCasesRequest( "test-reads", cReads );
    request.scans.upper = "upper.stl";
    request.casePath = "case.zip";
    EXPECT_EQ(
        sCheckError( request ), "test-reads: case file is continued as it is, scans are only for case made of them." );

    request = sCasesRequest( "test-reads", cReads );
    request.scans.upper = "upper.stl";
    request.casesRoot = std::filesystem::temp_directory_path();
    EXPECT_EQ(
        sCheckError( request ), "test-reads: case file is continued as it is, scans are only for case made of them." );
}

TEST( SmileInspectorTests_ConsoleTask, ScansBesideCaseOfCmsAreFilesInIt )
{
    auto request = sCasesRequest( "test-reads", cReads );
    request.scans.upper = "input/upper.stl";
    request.caseId = "7";
    EXPECT_EQ( sCheckError( request ), "" );
    ASSERT_EQ( request.params.cases.size(), 1u );
    EXPECT_EQ( request.params.cases.front().cmsId, "7" );
    EXPECT_EQ( request.params.cases.front().scans.upper, std::filesystem::path( "input/upper.stl" ) );

    request = sCasesRequest( "test-reads", cReads );
    request.scans.upper = "input/upper.stl";
    request.caseIds = { "1", "2" };
    EXPECT_EQ( sCheckError( request ), "test-reads: scans belong to one case, not to several." );
}

TEST( SmileInspectorTests_ConsoleTask, BothPairsOfScanKeysAreRead )
{
    const MR::UniqueTemporaryFolder folder;
    const std::filesystem::path root = folder;
    for ( const std::string keys :
          { R"("scan_upper": "u.stl", "scan_lower": "https://host/l.stl?a=1")",
            R"("upper_scan": "u.stl", "lower_scan": "https://host/l.stl?a=1")",
            R"("scan_upper": "u.stl", "upper_scan": "u.stl", "lower_scan": "https://host/l.stl?a=1")" } )
    {
        const auto request = sReadScansTask( root, keys );
        ASSERT_TRUE( request ) << keys << ": " << request.error();
        // path is taken from folder of task, URL as it is
        EXPECT_EQ( request->scans.upper, root / "u.stl" ) << keys;
        EXPECT_EQ( request->scans.lower.string(), "https://host/l.stl?a=1" ) << keys;
    }
    const auto different = sReadScansTask( root, R"("scan_upper": "a.stl", "upper_scan": "b.stl")" );
    ASSERT_FALSE( different );
    EXPECT_EQ( different.error(), "\"scan_upper\" and \"upper_scan\" differ: give one of them." );
}

TEST( SmileInspectorTests_ConsoleTask, ScansOfCaseOfCmsAreNotPathsOnDisk )
{
    const MR::UniqueTemporaryFolder folder;
    const auto request = sReadScansTask( folder, R"("case_id": "7", "scan_upper": "input/upper.stl")" );
    ASSERT_TRUE( request ) << request.error();
    EXPECT_EQ( PathUtils::pathToString( request->scans.upper ), "input/upper.stl" );
}

TEST( SmileInspectorTests_ConsoleTask, UrlIsNotFileOfCaseOfCms )
{
    const std::string refused = "test-reads: scans beside case_id are files of that case, not URL.";
    const MR::UniqueTemporaryFolder folder;
    const auto task = sReadScansTask( folder, R"("case_id": "7", "scan_lower": "https://host/l.stl?a=1")" );
    ASSERT_FALSE( task );
    EXPECT_EQ( task.error(), refused );

    auto request = sCasesRequest( "test-reads", cReads );
    request.caseId = "7";
    request.scans.upper = "http://host/u.stl";
    EXPECT_EQ( sCheckError( request ), refused );
}

TEST( SmileInspectorTests_ConsoleTask, CaseOfScansIsNamedByItsCaseName )
{
    ConsoleTask::CaseSource source{ .scans = { .upper = "https://host/upper.stl?signature=1" } };
    // URL may carry signature: it is not name
    EXPECT_EQ( source.name(), "console_run" );
    source.names.caseName = "P7235";
    EXPECT_EQ( source.name(), "P7235" );
}

TEST( SmileInspectorTests_ConsoleTask, KeysOfNamesAndFolderHaveOldNames )
{
    sCasesRequest( "test-stores", cStores );
    const MR::UniqueTemporaryFolder folder;
    const std::filesystem::path root = folder;
    for ( const std::string keys :
          { R"("output_directory": "out", "patientFirstName": "A", "patientLastName": "B")",
            R"("out_dir": "out", "patient_first": "A", "patient_last": "B")" } )
    {
        ConsoleTask::RunArgs args;
        args.taskPath = root / "task.json";
        std::ofstream( args.taskPath ) << R"({ "scenario": "test-stores", "scan_upper": "u.stl", )" << keys << " }";
        const auto read = ConsoleTask::finishRunArgs( args, {} );
        ASSERT_TRUE( read ) << keys << ": " << read.error();
        EXPECT_EQ( args.request.params.outputDirectory, root / "out" ) << keys;
        EXPECT_EQ( args.request.params.patientFirstName, "A" ) << keys;
        EXPECT_EQ( args.request.params.cases.front().names.patientLast, "B" ) << keys;
    }
}

TEST( SmileInspectorTests_ConsoleTask, CaseIsWorkedOnStoredAndClosed )
{
    LoopContext ctx( { "1" }, {} );
    EXPECT_TRUE( sWorkOnCases( ctx ).has_value() );
    EXPECT_EQ( ctx.steps, ( std::vector<std::string>{ "open 1", "work", "store", "close" } ) );
}

TEST( SmileInspectorTests_ConsoleTask, SkippedCaseIsNotWorkedOn )
{
    LoopContext ctx( { "1", "2" }, { { "1", ConsoleTask::CaseOpening{ .skipped = "status DONE, NEW is taken" } } } );
    EXPECT_TRUE( sWorkOnCases( ctx ).has_value() );
    EXPECT_EQ( ctx.steps, ( std::vector<std::string>{ "open 1", "close", "open 2", "work", "store", "close" } ) );
    const Json::Value& fields = ctx.report().fields;
    EXPECT_EQ( fields["cases"]["ok"].asInt(), 1 );
    EXPECT_EQ( fields["cases"]["skipped"].asInt(), 1 );
    EXPECT_EQ( fields["cases"]["failed"].asInt(), 0 );
    ASSERT_EQ( fields["case_results"].size(), 2u );
    EXPECT_EQ( fields["case_results"][0]["case"].asString(), "1" );
    EXPECT_EQ( fields["case_results"][0]["status"].asString(), "skipped" );
    EXPECT_EQ( fields["case_results"][0]["reason"].asString(), "status DONE, NEW is taken" );
    EXPECT_EQ( fields["case_results"][1]["status"].asString(), "ok" );
}

TEST( SmileInspectorTests_ConsoleTask, RunWithEveryCaseSkippedFails )
{
    LoopContext ctx( { "1" }, { { "1", ConsoleTask::CaseOpening{ .skipped = "status DONE, NEW is taken" } } } );
    const auto ended = sWorkOnCases( ctx );
    ASSERT_FALSE( ended.has_value() );
    EXPECT_EQ( ended.error(), "no case to work on: 1: status DONE, NEW is taken" );
}

TEST( SmileInspectorTests_ConsoleTask, FailedCaseDoesNotStopOthers )
{
    LoopContext ctx( { "1", "bad work", "3" }, { { "1", MR::unexpected( std::string( "not opened" ) ) } } );
    const auto ended = sWorkOnCases( ctx );
    ASSERT_FALSE( ended.has_value() );
    EXPECT_EQ( ended.error(), "2 of 3 cases failed: 1: not opened" );
    EXPECT_EQ(
        ctx.steps,
        ( std::vector<std::string>{
            "open 1", "close", "open bad work", "work", "close", "open 3", "work", "store", "close" } ) );
}

TEST( SmileInspectorTests_ConsoleTask, StoppedRunFinishesCaseInWork )
{
    LoopContext ctx( { "1", "stop", "3", "4" }, {} );
    const auto ended = sWorkOnCases( ctx );
    ASSERT_FALSE( ended.has_value() );
    EXPECT_EQ( ended.error(), "stopped on request: 2 of 4 cases done, 2 not started" );
    EXPECT_EQ(
        ctx.steps,
        ( std::vector<std::string>{ "open 1", "work", "store", "close", "open stop", "work", "store", "close" } ) );
    EXPECT_EQ( ctx.report().fields["case_results"].size(), 2u );

    LoopContext failed( { "bad work", "stop", "3" }, {} );
    const auto failedEnded = sWorkOnCases( failed );
    ASSERT_FALSE( failedEnded.has_value() );
    EXPECT_EQ(
        failedEnded.error(), "stopped on request: 2 of 3 cases done, 1 not started; 1 failed: bad work: work failed" );
}

TEST( SmileInspectorTests_ConsoleTask, RunStoppedInLastCaseSucceeds )
{
    LoopContext ctx( { "1", "stop" }, {} );
    EXPECT_TRUE( sWorkOnCases( ctx ).has_value() );
    // request was for that run only
    LoopContext next( { "1", "2" }, {} );
    EXPECT_TRUE( sWorkOnCases( next ).has_value() );
    EXPECT_EQ( next.steps.size(), 8u );
}

TEST( SmileInspectorTests_ConsoleTask, CaseInWorkIsToldWhileItIs )
{
    EXPECT_FALSE( ConsoleTask::caseInWork().has_value() );
    LoopContext ctx( { "1", "2" }, {} );
    std::vector<std::string> told;
    bool ended = false;
    ConsoleTask::runOverCases(
        ctx,
        [&told](
            const ConsoleTask::CaseSource&, const MR::Expected<void>&,
            const std::function<void( ConsoleTask::CaseResult )>& done )
        {
            const auto at = ConsoleTask::caseInWork();
            told.push_back( at ? fmt::format( "{} {}/{}", at->name, at->done, at->total ) : "none" );
            done( ConsoleTask::CaseOutcome::Ok );
        },
        [&ended]( const ConsoleTask::CaseTally& ) { ended = true; } );
    for ( int i = 0; i < 100 && !ended; ++i )
        testMainLoop()->drain( std::chrono::milliseconds( 1 ) );
    EXPECT_TRUE( ended );
    EXPECT_EQ( told, ( std::vector<std::string>{ "1 0/2", "2 1/2" } ) );
    EXPECT_FALSE( ConsoleTask::caseInWork().has_value() );
}

TEST( SmileInspectorTests_ConsoleTask, ReportIsWrittenAfterEachCase )
{
    const MR::UniqueTemporaryFolder folder;
    LoopContext ctx( { "1", "2" }, {} );
    ctx.report().statusPath = std::filesystem::path( folder ) / "report.json";
    EXPECT_TRUE( sWorkOnCases( ctx ).has_value() );
    // context of test writes nothing at end: what is there is written by loop
    const auto report = MR::deserializeJsonValue( ctx.report().statusPath );
    ASSERT_TRUE( report.has_value() ) << report.error();
    EXPECT_EQ( ( *report )["error"].asString(), "interrupted after 2" );
    EXPECT_EQ( ( *report )["case_results"].size(), 2u );
}

TEST( SmileInspectorTests_ConsoleTask, ReportOfEarlierRunIsRemovedBeforeRun )
{
    const MR::UniqueTemporaryFolder folder;
    ConsoleTask::Report report;
    EXPECT_TRUE( report.prepare().has_value() ) << "no report asked for";
    report.statusPath = std::filesystem::path( folder ) / "new" / "report.json";
    EXPECT_TRUE( report.prepare().has_value() );
    EXPECT_TRUE( std::filesystem::is_directory( report.statusPath.parent_path() ) );
    EXPECT_FALSE( std::filesystem::exists( report.statusPath ) );
    std::ofstream( report.statusPath ) << R"({ "status": "ok" })";
    EXPECT_TRUE( report.prepare().has_value() );
    EXPECT_FALSE( std::filesystem::exists( report.statusPath ) );
}

TEST( SmileInspectorTests_ConsoleTask, ReportListsOnlyFilesOfItsRun )
{
    const MR::UniqueTemporaryFolder folder;
    const std::filesystem::path root = folder;
    const auto output = root / "output";
    std::filesystem::create_directory( output );
    for ( const char* const name : { "old.zip", "again.zip" } )
    {
        std::ofstream( output / name ) << "old";
        std::filesystem::last_write_time(
            output / name, std::filesystem::file_time_type::clock::now() - std::chrono::hours( 1 ) );
    }
    ConsoleTask::Report report;
    report.statusPath = root / "report.json";
    report.outputDirectory = output;
    ASSERT_TRUE( report.prepare().has_value() );
    std::ofstream( output / "again.zip" ) << "new";
    std::ofstream( output / "new.zip" ) << "new";
    report.write( true, {} );
    const auto written = MR::deserializeJsonValue( report.statusPath );
    ASSERT_TRUE( written.has_value() ) << written.error();
    std::set<std::string> files;
    for ( const auto& file : ( *written )["files"] )
        files.insert( file.asString() );
    EXPECT_EQ( files, ( std::set<std::string>{ "again.zip", "new.zip" } ) );
    EXPECT_TRUE( std::filesystem::exists( output / "old.zip" ) );
}

TEST( SmileInspectorTests_ConsoleTask, StartOfRunIsByClockOfOutputDirectory )
{
    const MR::UniqueTemporaryFolder folder;
    const std::filesystem::path root = folder;
    const auto output = root / "output";
    std::filesystem::create_directory( output );
    ConsoleTask::Report report;
    report.statusPath = root / "report.json";
    report.outputDirectory = output;
    // clock of report is hour ahead of that of output
    report.startedAt = std::filesystem::file_time_type::clock::now() + std::chrono::hours( 1 );
    report.markStart( output );
    EXPECT_TRUE( std::filesystem::is_empty( output ) );
    std::ofstream( output / "new.zip" ) << "new";
    report.write( true, {} );
    const auto written = MR::deserializeJsonValue( report.statusPath );
    ASSERT_TRUE( written.has_value() ) << written.error();
    ASSERT_EQ( ( *written )["files"].size(), 1u );
    EXPECT_EQ( ( *written )["files"][0].asString(), "new.zip" );

    report.markStart( root / "not made yet" );
    EXPECT_EQ( report.startedAt, std::filesystem::file_time_type::min() );
    EXPECT_FALSE( std::filesystem::exists( root / "not made yet" ) );
}

TEST( SmileInspectorTests_ConsoleTask, ReportThatCannotBeRemovedIsEmptied )
{
    const MR::UniqueTemporaryFolder folder;
    ConsoleTask::Report report;
    report.statusPath = std::filesystem::path( folder ) / "report.json";
    std::ofstream( report.statusPath ) << R"({ "status": "ok" })";
    // on Windows open file is not removed, as one mounted into container
    const std::ifstream reader( report.statusPath );
    EXPECT_TRUE( report.prepare().has_value() );
    std::error_code ec;
    EXPECT_TRUE(
        !std::filesystem::exists( report.statusPath, ec ) || std::filesystem::file_size( report.statusPath, ec ) == 0 );
}

#ifndef _WIN32
TEST( SmileInspectorTests_ConsoleTask, LinkGivenAsReportIsKept )
{
    const MR::UniqueTemporaryFolder folder;
    const std::filesystem::path root = folder;
    std::ofstream( root / "file" ) << R"({ "status": "ok" })";
    for ( const auto& target : { root / "file", std::filesystem::path( "/dev/null" ) } )
    {
        ConsoleTask::Report report;
        report.statusPath = root / ( "to " + PathUtils::pathToString( target.filename() ) );
        std::filesystem::create_symlink( target, report.statusPath );
        EXPECT_TRUE( report.prepare().has_value() ) << target;
        EXPECT_TRUE( std::filesystem::is_symlink( report.statusPath ) ) << target;
    }
    EXPECT_EQ( std::filesystem::file_size( root / "file" ), 0u );
}
#endif

TEST( SmileInspectorTests_ConsoleTask, ReportThatCannotBeWrittenIsRefused )
{
    const MR::UniqueTemporaryFolder folder;
    const std::filesystem::path root = folder;
    std::ofstream( root / "file" ) << "x";
    std::filesystem::create_directory( root / "folder" );
    for ( const auto& path : { root / "file" / "report.json", root / "file" / "sub" / "report.json", root / "folder" } )
    {
        ConsoleTask::Report report;
        report.statusPath = path;
        const auto prepared = report.prepare();
        ASSERT_FALSE( prepared.has_value() ) << path;
        EXPECT_NE( prepared.error().find( PathUtils::pathToString( path ) ), std::string::npos ) << prepared.error();
    }
    EXPECT_TRUE( std::filesystem::is_directory( root / "folder" ) );
}

TEST( SmileInspectorTests_ConsoleTask, OutputDirectoryIsMadeBeforeRun )
{
    const auto request = sCasesRequest( "test-stores", cStores );
    const MR::UniqueTemporaryFolder folder;
    const std::filesystem::path root = folder;
    const std::string scan = R"("scan_upper": "u.stl", )";
    EXPECT_TRUE( sReadTask( root, request, scan + R"("output_directory": "out")" ).has_value() );
    EXPECT_TRUE( std::filesystem::is_directory( root / "out" ) );

    std::ofstream( root / "file" ) << "x";
    const auto refused = sReadTask( root, request, scan + R"("output_directory": "file/out")" );
    ASSERT_FALSE( refused.has_value() );
    EXPECT_NE( refused.error().find( PathUtils::pathToString( root / "file" / "out" ) ), std::string::npos )
        << refused.error();
}

TEST( SmileInspectorTests_ConsoleTask, RunOverCasesFailsWithAnyOfThem )
{
    const auto errorOf = []( const ConsoleTask::CaseTally& tally, const ConsoleTask::AllSkipped allSkipped )
    {
        const auto result = ConsoleTask::resultOfCases( tally, allSkipped );
        return result ? std::string{} : result.error();
    };
    for ( const auto allSkipped : { ConsoleTask::AllSkipped::Fails, ConsoleTask::AllSkipped::Succeeds } )
    {
        EXPECT_EQ( errorOf( { .ok = 2, .skipped = 1, .firstSkipped = "a: locked" }, allSkipped ), "" );
        EXPECT_EQ(
            errorOf( { .ok = 2, .failed = 1, .firstFailed = "b: broken", .failedReason = "broken" }, allSkipped ),
            "1 of 3 cases failed: b: broken" );
        // only case: told without its name
        EXPECT_EQ(
            errorOf( { .failed = 1, .firstFailed = "b: broken", .failedReason = "broken" }, allSkipped ), "broken" );
        EXPECT_EQ( errorOf( {}, allSkipped ), "no case to work on" );
    }
    const ConsoleTask::CaseTally skipped{ .skipped = 2, .firstSkipped = "a: locked" };
    EXPECT_EQ( errorOf( skipped, ConsoleTask::AllSkipped::Fails ), "no case to work on: a: locked" );
    EXPECT_EQ( errorOf( skipped, ConsoleTask::AllSkipped::Succeeds ), "" );
}

TEST( SmileInspectorTests_ConsoleTask, OnlyCaseFailsWithItsOwnError )
{
    LoopContext ctx( { "bad work" }, {} );
    const auto ended = sWorkOnCases( ctx );
    ASSERT_FALSE( ended.has_value() );
    EXPECT_EQ( ended.error(), "work failed" );
    EXPECT_TRUE( ctx.report().fields["case_results"].isNull() );
}
