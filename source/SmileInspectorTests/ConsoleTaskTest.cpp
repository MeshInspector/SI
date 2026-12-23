#include "DataModelUtils/Console/ConsoleRun.h"
#include "DataModelUtils/Console/ConsoleScenario.h"
#include "DataModelUtils/Console/ConsoleTask.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{

constexpr ConsoleTask::CaseInput cOneCase{ .count = ConsoleTask::CaseCount::One };
constexpr ConsoleTask::CaseInput cOneCaseFile{ .count = ConsoleTask::CaseCount::One, .cms = false };
constexpr ConsoleTask::CaseInput cManyCases{ .count = ConsoleTask::CaseCount::Many };
constexpr ConsoleTask::CaseInput cWritesCase{ .count = ConsoleTask::CaseCount::One, .writesToCms = true };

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
    request.params.upperScan = "upper.stl";
    return request;
}

// Scenario that only declares cases it takes: rules of keys of case are common to every scenario
class CasesScenario : public ConsoleTask::IConsoleScenario
{
public:
    CasesScenario( std::string name, const ConsoleTask::CaseInput& input ) : name_( std::move( name ) ), input_( input )
    {}

    std::string name() const override { return name_; }

    ConsoleTask::CaseInput caseInput() const override { return input_; }

    void run( ConsoleTask::ConsoleScenarioContext& ) override {}
private:
    std::string name_;
    ConsoleTask::CaseInput input_;
};

// request of registered scenario declaring @p input
ConsoleTask::RunRequest sCasesRequest( const std::string& name, const ConsoleTask::CaseInput& input )
{
    if ( !ConsoleTask::findConsoleScenario( name ) )
        ConsoleTask::registerConsoleScenario( std::make_unique<CasesScenario>( name, input ) );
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

TEST( SmileInspectorTests_ConsoleTask, CaseStatusIsDoneUnlessGiven )
{
    auto request = sFastForwardRequest();
    const auto checked = ConsoleTask::checkRunRequest( request );
    ASSERT_TRUE( checked.has_value() ) << checked.error();
    EXPECT_EQ( request.params.caseStatus, CaseManagement::CaseStatus::DONE );
}

TEST( SmileInspectorTests_ConsoleTask, CaseStatusInProgressIsTaken )
{
    auto request = sFastForwardRequest();
    request.caseStatus = "IN_PROGRESS";
    const auto checked = ConsoleTask::checkRunRequest( request );
    ASSERT_TRUE( checked.has_value() ) << checked.error();
    EXPECT_EQ( request.params.caseStatus, CaseManagement::CaseStatus::IN_PROGRESS );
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

TEST( SmileInspectorTests_ConsoleTask, WorkflowTakesOneLockedCase )
{
    auto request = sFastForwardRequest();
    request.params.upperScan.clear();
    request.caseId = "7";
    ASSERT_TRUE( ConsoleTask::checkRunRequest( request ).has_value() );
    ASSERT_EQ( request.params.cases.size(), 1u );
    EXPECT_EQ( request.params.cases.front().cmsId, "7" );
    EXPECT_TRUE( request.params.lockCases );

    request = sFastForwardRequest();
    request.caseIds = { "1", "2" };
    const auto many = ConsoleTask::checkRunRequest( request );
    ASSERT_FALSE( many.has_value() );
    EXPECT_EQ( many.error(), "fast-forward works on one case: give case or case_id." );

    request = sFastForwardRequest();
    request.caseId = "7";
    request.lockCase = false;
    const auto unlocked = ConsoleTask::checkRunRequest( request );
    ASSERT_FALSE( unlocked.has_value() );
    EXPECT_EQ(
        unlocked.error(), "fast-forward writes to the CMS: its case is always locked, lock_case cannot be false." );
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
    auto request = sCasesRequest( "test-many-cases", cManyCases );
    request.casePath = "case.zip";
    request.lockCase = false;
    EXPECT_EQ( sCheckError( request ), "" );
}

TEST( SmileInspectorTests_ConsoleTask, ScenarioWithoutCasesRefusesThem )
{
    auto request = sCasesRequest( "test-no-case", {} );
    EXPECT_EQ( sCheckError( request ), "" );
    request.casesRoot = "cases";
    EXPECT_EQ(
        sCheckError( request ), "test-no-case takes no case: case, cases_root, case_id and case_ids are not for it." );
}

TEST( SmileInspectorTests_ConsoleTask, OneCaseScenarioTakesExactlyOne )
{
    auto request = sCasesRequest( "test-one-case", cOneCase );
    EXPECT_EQ( sCheckError( request ), "test-one-case requires a case: give case or case_id." );
    request.casePath = "a.zip";
    request.caseId = "7";
    EXPECT_EQ( sCheckError( request ), "test-one-case works on one case: give case or case_id." );

    request = sCasesRequest( "test-one-case", cOneCase );
    request.casesRoot = "cases";
    EXPECT_EQ( sCheckError( request ), "test-one-case works on one case: give case or case_id." );

    request = sCasesRequest( "test-one-case", cOneCase );
    request.caseId = "7";
    EXPECT_EQ( sCheckError( request ), "" );
    ASSERT_EQ( request.params.cases.size(), 1u );
    EXPECT_EQ( request.params.cases.front().cmsId, "7" );
    EXPECT_FALSE( request.params.lockCases );
}

TEST( SmileInspectorTests_ConsoleTask, CaseFileScenarioRefusesCaseOfCms )
{
    auto request = sCasesRequest( "test-case-file", cOneCaseFile );
    EXPECT_EQ( sCheckError( request ), "test-case-file requires a case: give case." );
    request.caseId = "7";
    EXPECT_EQ( sCheckError( request ), "test-case-file works on case files: case_id and case_ids are not for it." );
}

TEST( SmileInspectorTests_ConsoleTask, ManyCasesScenarioTakesFilesAndIds )
{
    auto request = sCasesRequest( "test-many-cases", cManyCases );
    EXPECT_EQ(
        sCheckError( request ), "test-many-cases requires cases: give case or cases_root, case_id or case_ids." );
    request.casePath = "a.zip";
    request.casesRoot = "no-such-folder";
    request.caseIds = { "1", "2" };
    EXPECT_EQ( sCheckError( request ), "test-many-cases: cases_root is not a directory: no-such-folder" );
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
    EXPECT_FALSE( request.params.lockCases );
}

TEST( SmileInspectorTests_ConsoleTask, ReadingScenarioLocksOnlyWhenAsked )
{
    auto request = sCasesRequest( "test-many-cases", cManyCases );
    request.caseIds = { "1" };
    request.lockCase = true;
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_TRUE( request.params.lockCases );
}

TEST( SmileInspectorTests_ConsoleTask, WritingScenarioAlwaysLocks )
{
    auto request = sCasesRequest( "test-writes-case", cWritesCase );
    request.caseId = "7";
    EXPECT_EQ( sCheckError( request ), "" );
    EXPECT_TRUE( request.params.lockCases );

    request = sCasesRequest( "test-writes-case", cWritesCase );
    request.caseId = "7";
    request.lockCase = false;
    EXPECT_EQ(
        sCheckError( request ),
        "test-writes-case writes to the CMS: its case is always locked, lock_case cannot be false." );
}

TEST( SmileInspectorTests_ConsoleTask, CaseSourceIsNamedByFileOrId )
{
    EXPECT_EQ( ( ConsoleTask::CaseSource{ .file = "dir/4_Matched.zip" } ).name(), "4_Matched" );
    EXPECT_EQ( ( ConsoleTask::CaseSource{ .cmsId = "0891032867" } ).name(), "0891032867" );
}
