#include "CaseChecks.h"
#include "SiUiTest.h"

// A case of the cloud opens by its id, typed into the Open Case dialog the way a user does, and is the one asked for.
// Needs the dev CMS and an account that can read the case.

namespace SmileInspectorUiTests
{

namespace
{

// A case of the account the tests run under on CI.
constexpr auto cCloudCaseId = "1148520312";
const UiPath cPopup = { "##OpenCase#popup" };

UiPath inPopup( const std::string& name )
{
    return { cPopup[0], name };
}

} // namespace

class OpenCase : public SiUiTest
{};

TEST_F( OpenCase, FromTheCloudById )
{
    ASSERT_TRUE( waitForEntry( { "QuickAccess", "Open Case" } ) );
    ASSERT_TRUE( press( { "QuickAccess", "Open Case" } ) );
    ASSERT_TRUE( waitForEntry( cPopup ) );
    ASSERT_TRUE( write( inPopup( "##search_cases" ), std::string( cCloudCaseId ) ) );
    ASSERT_TRUE( press( inPopup( "Open by cloud ID" ), std::chrono::seconds( 30 ) ) );

    // the case is downloaded, then opened - unless the CMS refuses it, which puts up "Unable to Open Case" at once
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes( 3 );
    while ( !waitUntil(
        [] { return DataModel::isCaseOpened(); }, "the case of the cloud opens", std::chrono::seconds( 2 ) ) )
    {
        // the progress bar of the download is a modal too, so only the error dialog itself counts
        const auto blocked = blockedStatus();
        ASSERT_EQ( blocked.find( "Unable to Open Case" ), std::string::npos )
            << "case " << cCloudCaseId << " did not open, and the UI is " << blocked
            << " - the log says why; the account the tests run under must be able to read the case";
        ASSERT_LT( std::chrono::steady_clock::now(), deadline ) << "case " << cCloudCaseId << " did not open in 3 min";
    }
    ASSERT_TRUE( waitForProgressBar() );
    ASSERT_TRUE( waitForEntryGone( cPopup ) );

    std::string cloudId;
    std::vector<std::string> errors;
    runOnGui(
        [&]
        {
            cloudId = DataModel::Case::instance().getCloudCMSId();
            errors = checkOpenCase( {} );
        } );
    EXPECT_EQ( cloudId, cCloudCaseId ) << "another case opened";
    for ( const auto& error : errors )
        ADD_FAILURE() << error;
}

} // namespace SmileInspectorUiTests
