#include "DataModelUtils/CaseManagementOpenRequest.h"
#include "DataModelUtils/CaseManagementRevisions.h"
#include "DataModelUtils/WebServices/SignInLink.h"

#include "DataModel/Case.h"

#include "Utils/StringUtils.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace CaseManagement
{

namespace
{

// argv as the application gets it, with the executable in front
OpenCaseRequest parseArgs( std::vector<std::string> args )
{
    args.insert( args.begin(), "SmileInspectorApp.exe" );
    std::vector<char*> argv;
    for ( auto& arg : args )
        argv.push_back( arg.data() );
    return parseOpenCaseArgs( int( argv.size() ), argv.data() );
}

} // namespace

TEST( SmileInspectorTests_OpenCaseRequest, TheKeysOfAQueryAreRead )
{
    const auto request = parseOpenCaseQuery(
        "?caseCode=123&revisionUid=abc&createRevisionFromUid=def&newRevisionName=Rev%202&allowedRevisionUids=a,b"
        "&ref=token-1&devmode=1" );

    EXPECT_EQ( request.caseCode, "123" );
    EXPECT_EQ( request.revisionUid, "abc" );
    EXPECT_EQ( request.createRevisionFromUid, "def" );
    EXPECT_EQ( request.newRevisionName, "Rev 2" );
    EXPECT_EQ( request.allowedRevisionUids, ( std::vector<std::string>{ "a", "b" } ) );
    EXPECT_EQ( request.publicToken, "token-1" );
    EXPECT_TRUE( request.devMode );
}

TEST( SmileInspectorTests_OpenCaseRequest, AQueryWithoutThePartsComesBackEmptyAndUnknownKeysAreSkipped )
{
    const auto request = parseOpenCaseQuery( "somethingElse=1&caseCode=&revisionUid" );

    EXPECT_TRUE( request.caseCode.empty() );
    EXPECT_TRUE( request.revisionUid.empty() );
    EXPECT_FALSE( request.devMode );
    EXPECT_TRUE( parseOpenCaseQuery( "" ).caseCode.empty() );
}

TEST( SmileInspectorTests_OpenCaseRequest, AValueOfAQueryIsDecoded )
{
    const auto request = parseOpenCaseQuery( "caseCode=a%2Fb&revisionUid=one%20two&ref=a+b%3D" );

    EXPECT_EQ( request.caseCode, "a/b" );
    EXPECT_EQ( request.revisionUid, "one two" );
    EXPECT_EQ( request.publicToken, "a+b=" ); // a plus stays a plus: a base64 token comes through whole
    EXPECT_EQ( Utils::Strings::percentDecode( "%zz%4" ), "%zz%4" ); // not an escape, left as it stands
    EXPECT_EQ( Utils::Strings::percentDecode( Utils::Strings::percentEncode( "a/b c+d=" ) ), "a/b c+d=" );
}

TEST( SmileInspectorTests_OpenCaseRequest, TheCommandLineCarriesTheSameRequest )
{
    const auto request = parseArgs(
        { "-noSplash", "-caseCode", "123", "-revisionUid", "abc", "-createRevisionFromUid", "def", "-newRevisionName",
          "Rev 2", "-allowedRevisionUids", "a,b", "-token", "token-1" } );

    EXPECT_EQ( request.caseCode, "123" );
    EXPECT_EQ( request.revisionUid, "abc" );
    EXPECT_EQ( request.createRevisionFromUid, "def" );
    EXPECT_EQ( request.newRevisionName, "Rev 2" );
    EXPECT_EQ( request.allowedRevisionUids, ( std::vector<std::string>{ "a", "b" } ) );
    EXPECT_EQ( request.publicToken, "token-1" );
}

TEST( SmileInspectorTests_OpenCaseRequest, TheOldFlagOfTheCaseStillWorks )
{
    const auto request = parseArgs( { "-caseId", "123" } );

    EXPECT_EQ( request.caseCode, "123" );
}

TEST( SmileInspectorTests_OpenCaseRequest, AFlagOfSomebodyElseAndAFlagWithoutAValueAreLeftAlone )
{
    const auto request = parseArgs( { "-config.technical.LogLevel", "info", "-caseCode" } );

    EXPECT_TRUE( request.caseCode.empty() );
    EXPECT_TRUE( parseArgs( {} ).caseCode.empty() );
}

TEST( SmileInspectorTests_OpenCaseRequest, TheActionOfADeepLinkIsItsHost )
{
    EXPECT_EQ( deepLinkAction( "smileinspector://case?caseCode=123" ), "case" );
    EXPECT_EQ( deepLinkAction( "oracad://case/?caseCode=123" ), "case" );
    // sign-in: the browser returns to the bare scheme
    EXPECT_EQ( deepLinkAction( "smileinspector:///?email=a%40b.c&refresh-token=t" ), "" );
    EXPECT_EQ( deepLinkAction( "smileinspector://something?x=1" ), "something" );
    EXPECT_EQ( deepLinkAction( "not a link" ), "" );
}

TEST( SmileInspectorTests_OpenCaseRequest, ACaseLinkOnTheCommandLineCarriesTheRequest )
{
    const auto request = parseArgs(
        { "-url",
          "smileinspector://case?caseCode=123&revisionUid=abc&createRevisionFromUid=def"
          "&newRevisionName=Rev%202&ref=a+b%3D" } );

    EXPECT_EQ( request.caseCode, "123" );
    EXPECT_EQ( request.revisionUid, "abc" );
    EXPECT_EQ( request.createRevisionFromUid, "def" );
    EXPECT_EQ( request.newRevisionName, "Rev 2" );
    EXPECT_EQ( request.publicToken, "a+b=" );
}

TEST( SmileInspectorTests_OpenCaseRequest, ALinkOfAnotherKindOpensNothing )
{
    EXPECT_TRUE( parseArgs( { "-url", "smileinspector:///?email=a%40b.c&refresh-token=t" } ).caseCode.empty() );
    EXPECT_TRUE( parseArgs( { "-url", "smileinspector://something?caseCode=123" } ).caseCode.empty() );
    EXPECT_TRUE( parseArgs( { "-url", "smileinspector://case" } ).caseCode.empty() );
}

TEST( SmileInspectorTests_OpenCaseRequest, ACaseLinkIsReadAsThePageQueryIs )
{
    const auto request = parseOpenCaseLink( "smileinspector://case?caseCode=123&createRevisionFromUid=def&ref=a+b%3D" );
    ASSERT_TRUE( request );
    EXPECT_EQ( request->caseCode, "123" );
    EXPECT_EQ( request->createRevisionFromUid, "def" );
    EXPECT_EQ( request->publicToken, "a+b=" );

    EXPECT_FALSE( parseOpenCaseLink( "smileinspector:///?email=a%40b.c&refresh-token=t" ) );
    EXPECT_FALSE( parseOpenCaseLink( "smileinspector://something?caseCode=123" ) );
    EXPECT_FALSE( parseOpenCaseLink( "smileinspector://case" ) );
}

TEST( SmileInspectorTests_OpenCaseRequest, AFragmentIsNotPartOfTheCaseLinkQuery )
{
    const auto request = parseOpenCaseLink( "smileinspector://case?caseCode=123&revisionUid=abc#top" );
    ASSERT_TRUE( request );
    EXPECT_EQ( request->caseCode, "123" );
    EXPECT_EQ( request->revisionUid, "abc" );
}

TEST( SmileInspectorTests_OpenCaseRequest, TheStoreKeepsTheRequestUntilItsCaseCloses )
{
    setOpenCaseRequest( { .caseCode = "123", .revisionUid = "abc", .allowedRevisionUids = { "a", "b" } } );
    EXPECT_TRUE( hasCaseToOpen() );
    EXPECT_EQ( getOpenCaseRequest().revisionUid, "abc" );

    // the case code is taken once, the rest serves the case being opened
    updateOpenCaseRequest( []( OpenCaseRequest& request ) { request.caseCode.clear(); } );
    EXPECT_FALSE( hasCaseToOpen() );
    EXPECT_TRUE( isRevisionAllowed( "a" ) );
    EXPECT_FALSE( isRevisionAllowed( "c" ) );

    DataModel::signal()( Event::Type::CaseClosed );
    EXPECT_TRUE( getOpenCaseRequest().revisionUid.empty() );
    EXPECT_TRUE( isRevisionAllowed( "c" ) ); // no whitelist - everything is visible
}

TEST( SmileInspectorTests_OpenCaseRequest, ClearingTheStoreForgetsEverything )
{
    setOpenCaseRequest( { .caseCode = "123", .allowedRevisionUids = { "a" } } );
    clearOpenCaseRequest();
    EXPECT_FALSE( hasCaseToOpen() );
    EXPECT_TRUE( isRevisionAllowed( "z" ) );
}

TEST( SmileInspectorTests_RevisionFileName, TheUidIsReadFromTheName )
{
    const std::string uid = "fa3f3a3d-de91-4748-863e-0238b383c7f5";
    EXPECT_EQ(
        revisionUidFromFileName( "revisions/case_si_3059170535_revision_2026_10_20_17_04_49_" + uid + ".sir" ), uid );
}

TEST( SmileInspectorTests_RevisionFileName, TheNameWeWriteIsReadBack )
{
    const std::string uid = "fa3f3a3d-de91-4748-863e-0238b383c7f5";
    const auto name = PathUtils::pathToString(
        DataModel::composeCaseFileNameForCMSWithExtension( "3059170535", DataModel::CaseFileType::Revision, uid ) );
    EXPECT_EQ( revisionUidFromFileName( name ), uid ) << name;
    EXPECT_EQ( name.find( "__" ), std::string::npos ) << name;

    // summary is found by this substring; json, with nothing between its time and extension
    const auto summary = PathUtils::pathToString(
        DataModel::composeCaseFileNameForCMSWithExtension( "3059170535", DataModel::CaseFileType::RevisionsSummary ) );
    EXPECT_NE( summary.find( "_revisions_summary_" ), std::string::npos ) << summary;
    EXPECT_TRUE( summary.ends_with( ".json" ) ) << summary;
    EXPECT_EQ( summary.find( "_.json" ), std::string::npos ) << summary;
}

TEST( SmileInspectorTests_RevisionFileName, OtherFilesGiveNoUid )
{
    EXPECT_TRUE(
        revisionUidFromFileName( "revisions/case_si_3059170535_revisions_summary_2026_09_08_08_10_45_" ).empty() );
    EXPECT_TRUE( revisionUidFromFileName( "case_si_3059170535.zip" ).empty() );
    EXPECT_TRUE( revisionUidFromFileName( "case_si_3059170535_revision_2026_10_20_17_04_49_.sir" ).empty() );
    EXPECT_TRUE( revisionUidFromFileName( "" ).empty() );
}

} // namespace CaseManagement

namespace WebServices
{

TEST( SmileInspectorTests_SignInLink, TheTokenAndTheEmailAreRead )
{
    const auto link = parseSignInLink( "smileinspector:///?email=a%2Bb%40x.com&refresh-token=t.1+2" );
    ASSERT_TRUE( link );
    EXPECT_EQ( link->email, "a+b@x.com" );
    EXPECT_EQ( link->refreshToken, "t.1+2" ); // '+' is no space
}

TEST( SmileInspectorTests_SignInLink, AFragmentIsNotPartOfTheToken )
{
    const auto link = parseSignInLink( "smileinspector:///?email=a@x.com&refresh-token=t.1#_=_" );
    ASSERT_TRUE( link );
    EXPECT_EQ( link->refreshToken, "t.1" );
}

TEST( SmileInspectorTests_SignInLink, NoTokenNoSignIn )
{
    EXPECT_FALSE( parseSignInLink( "smileinspector:///?email=a@x.com" ) );
    EXPECT_FALSE( parseSignInLink( "smileinspector:///?email=a@x.com&refresh-token=" ) );
    EXPECT_FALSE( parseSignInLink( "smileinspector://" ) );
}

} // namespace WebServices
