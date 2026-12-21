#include "DataModelUtils/Console/ConsoleRun.h"
#include "DataModelUtils/Console/ConsoleScenario.h"
#include "DataModelUtils/Console/ConsoleTask.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace
{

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
