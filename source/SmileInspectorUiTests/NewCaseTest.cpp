#include "SiUiTest.h"

#include "DataModelUtils/WebServices/WebApi.h"
#include "DataModelUtils/WebServices/WebRequestFuture.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "MRViewer/MRUITestEngineControl.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewerSignals.h"

#include <random>

// A case of each type is made in the New Case dialog the way a user makes one, and the case the CMS gets is opened.
// Needs the dev CMS and an account that may create cases; the case it made is deleted from the CMS when it ends.

namespace SmileInspectorUiTests
{

namespace
{

namespace Control = MR::UI::TestEngine::Control;

const std::string cDialog = "Create New Case";

struct NewCaseType
{
    std::string tab; // the label of its tab in the dialog
    Utils::CaseType type;
};

std::ostream& operator<<( std::ostream& out, const NewCaseType& t )
{
    return out << t.tab;
}

// A name nobody else gives a case, so a case a failed run left in the CMS is found by it: SITEST_ and 8 hex digits.
std::string uniqueCaseName()
{
    std::random_device device;
    return fmt::format( "SITEST_{:08x}", std::uniform_int_distribution<std::uint32_t>()( device ) );
}

// The text fields of the dialog that hold `value`. The fields are named by a random seed (TextInputControl), so the one
// to write into is told by what it already shows. Main thread only.
std::vector<std::string> fieldsHolding( const std::string& value )
{
    std::vector<std::string> fields;
    const auto entries = Control::listEntries( { cDialog } );
    if ( !entries )
        return fields;
    for ( const auto& entry : *entries )
    {
        if ( entry.name.rfind( "##TextInputControl_InputSeed", 0 ) != 0 )
            continue;
        if ( const auto read = Control::readValue<std::string>( { cDialog, entry.name } );
             read && read->value == value )
            fields.push_back( entry.name );
    }
    return fields;
}

// DELETE of the case from the CMS. The status code of the answer, 0 if none came.
int deleteFromCms( const std::string& cmsId )
{
    auto request = WebServices::makeAuthorizedRequest(
        WebServices::getEnvironment().webCaseManagementServiceUrl + "/" + cmsId, 30000 );
    if ( !request )
        return 0;
    request->request.setMethod( MR::WebRequest::Method::Delete );
    // MR::WebRequest answers with the status under "code" (RequestSync::responseCode reads another shape)
    const auto response = WebServices::sendRequestAndWait( request->request, { .timeoutMs = 30000 } );
    return response["code"].isInt() ? response["code"].asInt() : 0;
}

} // namespace

class NewCase : public SiUiTest, public ::testing::WithParamInterface<NewCaseType>
{
protected:
    // Every case the test made goes from the CMS, whatever happened to the test.
    void TearDown() override
    {
        // a test that failed half-way leaves the dialog open over everything
        if ( waitForEntry( { cDialog, "Cancel" }, std::chrono::milliseconds( 0 ) ) )
            EXPECT_TRUE( press( { cDialog, "Cancel" } ) );
        // a test that failed after the case was created never read its id: the open case still has it
        if ( cmsId_.empty() && !caseName_.empty() )
            runOnGui(
                [this]
                {
                    const auto& theCase = DataModel::Case::instance();
                    if ( DataModel::isCaseOpened() && theCase.getCaseName() == caseName_ )
                        cmsId_ = theCase.getCloudCMSId();
                } );
        SiUiTest::TearDown(); // closes the case first, which unlocks it
        if ( cmsId_.empty() )
            return;
        const int status = deleteFromCms( cmsId_ );
        EXPECT_TRUE( status / 100 == 2 || status == 404 )
            << "the case " << caseName_ << " (" << cmsId_ << ") was not deleted from the CMS: status " << status;
        Logs::info( "UI test: deleted the case {} ({}) from the CMS: status {}", caseName_, cmsId_, status );
    }

    // Drops the files onto the dialog the way they are dragged from Explorer. The point of the drag is off the window,
    // so the dialog as a whole takes them - and tells the upper and the lower scan by their names.
    void dropOnDialog( const std::vector<std::filesystem::path>& files )
    {
        auto& viewer = MR::getViewerInstance();
        runOnGui(
            [&viewer]
            {
                viewer.signals().dragEntranceSignal( true );
                viewer.signals().dragOverSignal( -10000, -10000 );
            } );
        skipFrames( 3 ); // a frame of the dialog under the drag picks where it lands
        bool taken = false;
        runOnGui( [&] { taken = viewer.dragDrop( files ); } );
        skipFrames( 3 );
        Logs::info( "UI test: dropped {} files on the dialog, taken: {}", files.size(), taken );
    }

    std::string caseName_;
    std::string cmsId_;
};

TEST_P( NewCase, CreatedInTheCms )
{
    const auto& caseType = GetParam();
    const auto suite = testCasesDir() / "..";
    const auto upperScan = suite / "scans" / "Jaw_Upper.ply";
    const auto lowerScan = suite / "scans" / "Jaw_Lower.ply";
    for ( const auto& file : { upperScan, lowerScan } )
        ASSERT_TRUE( std::filesystem::is_regular_file( file ) ) << PathUtils::pathToString( file ) << " is not there";

    ASSERT_TRUE( waitForEntry( { "Ribbon", "New Case" } ) );
    ASSERT_TRUE( press( { "Ribbon", "New Case" } ) );
    ASSERT_TRUE( waitForEntry( { cDialog } ) );
    ASSERT_TRUE( waitForEntry( { cDialog, "##" + caseType.tab } ) );
    ASSERT_TRUE( press( { cDialog, "##" + caseType.tab } ) );

    // The buttons that pick a scan or attach a file are not entries of the test engine, so the scans are dropped.
    // Supplementary files are left out: their drop area is a place on the screen a test cannot know.
    dropOnDialog( { upperScan, lowerScan } );

    // a dropped scan names the case after its folder; that field is the name, and it gets one of its own
    const auto scansFolder = PathUtils::pathToString( upperScan.parent_path().filename() );
    std::vector<std::string> nameFields;
    runOnGui( [&] { nameFields = fieldsHolding( scansFolder ); } );
    ASSERT_EQ( nameFields.size(), 1 ) << "not one field of the dialog holds the name \"" << scansFolder
                                      << "\" the scans gave the case; the dialog holds: "
                                      << describeGroup( { cDialog } );
    caseName_ = uniqueCaseName();
    ASSERT_TRUE( write( { cDialog, nameFields[0] }, caseName_ ) );

    // The rest - external id, the names of the patient and of the doctor, the comment - are told apart by nothing a
    // test sees, and the patient's names are required: every empty one is filled
    std::vector<std::string> emptyFields;
    runOnGui( [&] { emptyFields = fieldsHolding( "" ); } );
    for ( const auto& field : emptyFields )
        ASSERT_TRUE( write( { cDialog, field }, std::string( "UI test" ) ) );

    ASSERT_TRUE( press( { cDialog, "Create Case" }, std::chrono::seconds( 30 ) ) );
    // a case the CMS made and the application never opened has no id here: its name is all there is to find it by
    ASSERT_TRUE(
        waitUntil( [] { return DataModel::isCaseOpened(); }, "the created case opens", std::chrono::minutes( 3 ) ) )
        << "the case " << caseName_ << " may be left in the CMS";
    ASSERT_TRUE( waitForProgressBar( std::chrono::minutes( 3 ) ) );

    Utils::CaseType openedType = Utils::CaseType::Invalid;
    std::string openedName;
    runOnGui(
        [&]
        {
            const auto& theCase = DataModel::Case::instance();
            cmsId_ = theCase.getCloudCMSId();
            openedType = theCase.getCaseType();
            openedName = theCase.getCaseName();
        } );
    Logs::info( "UI test: created the case {} ({})", caseName_, cmsId_ );
    EXPECT_FALSE( cmsId_.empty() ) << "the created case has no id in the CMS";
    EXPECT_EQ( openedName, caseName_ ) << "the open case is not the one created";
    EXPECT_EQ( openedType, caseType.type ) << "the case is of another type than the tab chosen";
}

INSTANTIATE_TEST_SUITE_P(
    Types, NewCase,
    ::testing::Values(
        NewCaseType{ "Aligners", Utils::CaseType::Orthodontical }, NewCaseType{ "Retainer", Utils::CaseType::Retainer },
        NewCaseType{ "Night guards", Utils::CaseType::Nightguards } ),
    []( const auto& info )
    {
        auto name = info.param.tab;
        std::erase( name, ' ' );
        return name;
    } );

} // namespace SmileInspectorUiTests
