#include "CaseChecks.h"
#include "SiUiTest.h"

#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRMeshMeshDistance.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRViewer/MRUITestEngine.h"

#include <algorithm>
#include <cmath>

// A case goes through Final Position, Staging and Export the way a user takes it; the export folder and the case the
// export saves are sound. The folder is staged in the test engine: a CI runner has no desktop to show its dialog.

namespace SmileInspectorUiTests
{

namespace
{

struct ExportedCase
{
    std::string test; // the name of the test
    std::string file; // in test_suite/cases
    std::string name; // the name inside the case, which the exported files carry
    int stages = 0;
    bool comparedWithReference = false; // the lower model of stage 1 against reference_export.ctm
};

std::ostream& operator<<( std::ostream& out, const ExportedCase& c )
{
    return out << c.test;
}

// The one file in `folder` whose name ends with `suffix`.
std::optional<std::filesystem::path> findEndingWith( const std::filesystem::path& folder, const std::string& suffix )
{
    std::error_code ec;
    for ( const auto& entry : std::filesystem::directory_iterator( folder, ec ) )
    {
        const auto name = PathUtils::pathToString( entry.path().filename() );
        if ( entry.is_regular_file() && name.size() >= suffix.size() &&
             name.compare( name.size() - suffix.size(), suffix.size(), suffix ) == 0 )
            return entry.path();
    }
    return {};
}

// The farthest the two meshes get from each other, over the smaller of their bounding box diagonals: 0 the same,
// 1 and above nothing alike.
MR::Expected<float> relativeHausdorffDistance( const std::filesystem::path& a, const std::filesystem::path& b )
{
    auto meshA = MR::MeshLoad::fromAnySupportedFormat( a );
    if ( !meshA )
        return MR::unexpected( PathUtils::pathToString( a.filename() ) + ": " + meshA.error() );
    auto meshB = MR::MeshLoad::fromAnySupportedFormat( b );
    if ( !meshB )
        return MR::unexpected( PathUtils::pathToString( b.filename() ) + ": " + meshB.error() );
    const float distance = std::sqrt( MR::findMaxDistanceSq( *meshA, *meshB ) );
    const float diagonal = std::min( meshA->computeBoundingBox().diagonal(), meshB->computeBoundingBox().diagonal() );
    return distance / diagonal;
}

} // namespace

class Export : public SiUiTest, public ::testing::WithParamInterface<ExportedCase>
{};

TEST_P( Export, ThroughTheExportButton )
{
    const auto& exported = GetParam();
    const auto source = testCasesDir() / exported.file;
    ASSERT_TRUE( std::filesystem::is_regular_file( source ) ) << PathUtils::pathToString( source ) << " is not there";

    // The export saves the case into its own file and closes it (Close Case After Export is on by default), so the
    // test opens a copy: the case of the test suite stays as it is, and the copy is the saved case checked below.
    const MR::UniqueTemporaryFolder temp;
    ASSERT_TRUE( temp ) << "no temporary folder";
    const auto theCase = temp / exported.file;
    const auto exportFolder = temp / "export";
    std::error_code ec;
    std::filesystem::copy_file( source, theCase, ec );
    ASSERT_FALSE( ec ) << "cannot copy the case: " << ec.message();
    std::filesystem::create_directories( exportFolder, ec );
    ASSERT_FALSE( ec ) << "cannot create the export folder: " << ec.message();

    ASSERT_TRUE( openCaseLocal( theCase ) );

    // Final Position: redistribute
    ASSERT_TRUE( press( { "Ribbon", "Final Position" } ) );
    ASSERT_TRUE( waitForEntry( { "Final Position" } ) );
    ASSERT_TRUE( press( { "Final Position", "##Redistribute##FinalPosPlugin" } ) );

    // Staging: the changed final position greets with "staging reset may be required", closed the way a user does
    ASSERT_TRUE( press( { "Ribbon", "Next" } ) );
    ASSERT_TRUE( waitForProgressBar() );
    ASSERT_TRUE( waitForEntry( { "Staging" } ) );
    if ( waitForEntry( { "Staging", "Ok" }, std::chrono::seconds( 5 ) ) )
        ASSERT_TRUE( press( { "Staging", "Ok" } ) );

    // Leaving Staging checks the attachments, and a case that fails the check is asked whether to stay: the test leaves
    ASSERT_TRUE( press( { "Ribbon", "Next" } ) );
    if ( waitForEntry( { "Leave anyway" }, std::chrono::seconds( 5 ) ) )
        ASSERT_TRUE( press( { "Leave anyway" } ) );
    ASSERT_TRUE( waitForProgressBar() );
    ASSERT_TRUE( waitForEntry( { "Export" } ) );
    // the folder the dialog would ask for is staged; the button is enabled once the models of every stage are made
    runOnGui( [&exportFolder] { MR::UI::TestEngine::stageFileDialogPaths( { exportFolder } ); } );
    ASSERT_TRUE( press( { "Export", "Export##ExportLazyPlugin" }, std::chrono::minutes( 3 ) ) );
    // the export ends by saving the case and closing it
    ASSERT_TRUE( waitUntil(
        [] { return !DataModel::isCaseOpened(); }, "the case closes after the export", std::chrono::minutes( 2 ) ) );

    EXPECT_TRUE( std::filesystem::is_regular_file( exportFolder / ( exported.name + "_case.json" ) ) )
        << exported.name << "_case.json is not in the export folder";

    if ( exported.comparedWithReference )
    {
        // the files of the first stage
        const std::string prefix = exported.name + "_Setup_1";
        for ( const auto& name :
              { prefix + "_01_Lower_PrintableModel.stl", prefix + "_01_Upper_PrintableModel.stl",
                prefix + "_01_Lower_Trimline.pts", prefix + "_01_Upper_Trimline.pts" } )
            EXPECT_TRUE( std::filesystem::is_regular_file( exportFolder / name ) )
                << name << " is not in the export folder";

        // the lower model of the first stage is the one of the reference export, within 1% of its size
        const auto lower = relativeHausdorffDistance(
            exportFolder / ( prefix + "_01_Lower_PrintableModel.stl" ), testCasesDir() / "reference_export.ctm" );
        if ( lower )
            EXPECT_LE( *lower, 0.01f ) << "the lower model of stage 1 differs from reference_export.ctm";
        else
            ADD_FAILURE() << "cannot compare with the reference: " << lower.error();
    }

    // a printable model and a trimline for every stage and jaw, and the models whole - one component, no holes
    const MeshRules printableModel{ .noSelfCollisions = false, .noTunnels = false };
    for ( int stage = 1; stage <= exported.stages; ++stage )
        for ( const std::string jaw : { "Upper", "Lower" } )
        {
            const auto stageJaw = fmt::format( "_{:02}_{}_", stage, jaw );
            const auto model = findEndingWith( exportFolder, stageJaw + "PrintableModel.stl" );
            if ( !model )
                ADD_FAILURE() << "no *" << stageJaw << "PrintableModel.stl in the export folder";
            else
                for ( const auto& error : checkMeshFile( *model, printableModel ) )
                    ADD_FAILURE() << error;
            EXPECT_TRUE( findEndingWith( exportFolder, stageJaw + "Trimline.pts" ) )
                << "no *" << stageJaw << "Trimline.pts in the export folder";
        }

    // the case the export saved
    for ( const auto& error : checkSavedCaseFiles( theCase, temp / "saved_case" ) )
        ADD_FAILURE() << error;
    ASSERT_TRUE( openCaseLocal( theCase ) );
    std::vector<std::string> errors;
    runOnGui( [&errors] { errors = checkOpenCase(); } );
    for ( const auto& error : errors )
        ADD_FAILURE() << error;
}

INSTANTIATE_TEST_SUITE_P(
    Cases, Export,
    ::testing::Values(
        ExportedCase{ "Matched", "4_Matched.zip", "AllFeatures", 14, /*comparedWithReference=*/true },
        ExportedCase{ "Common", "case_si_3190594261.zip", "SomeCase", 10 } ),
    []( const auto& info ) { return info.param.test; } );

} // namespace SmileInspectorUiTests
