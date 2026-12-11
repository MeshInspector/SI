#include "CaseChecks.h"
#include "SiUiTest.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <algorithm>

// A case saved by an old version opens in this one, and what this one saves from it is a sound case: the saved zip
// is opened again, which also proves that the case this version saves opens in it.

namespace SmileInspectorUiTests
{

class BackwardCompatibility : public SiUiTest, public ::testing::WithParamInterface<std::string>
{};

TEST_P( BackwardCompatibility, OldCaseOpensAndSavesSound )
{
    const auto oldCase = testCasesDir() / GetParam();
    ASSERT_TRUE( std::filesystem::is_regular_file( oldCase ) ) << PathUtils::pathToString( oldCase ) << " is not there";

    const MR::UniqueTemporaryFolder temp;
    ASSERT_TRUE( temp ) << "no temporary folder";
    const auto savedCase = temp / GetParam();

    ASSERT_TRUE( openCaseLocal( oldCase ) );
    ASSERT_TRUE( saveCaseAs( savedCase ) );
    ASSERT_TRUE( closeCase() );

    for ( const auto& error : checkSavedCaseFiles( savedCase, temp / "saved_case" ) )
        ADD_FAILURE() << error;

    // the data model of the saved case opened again
    ASSERT_TRUE( openCaseLocal( savedCase ) );
    std::vector<std::string> errors;
    runOnGui( [&errors] { errors = checkOpenCase(); } );
    for ( const auto& error : errors )
        ADD_FAILURE() << error;
}

INSTANTIATE_TEST_SUITE_P(
    OldVersions, BackwardCompatibility, ::testing::Values( "v1.0.0.113.zip", "v1.0.7.158.zip", "v1.0.7.185.zip" ),
    []( const auto& info )
    {
        // test names allow only letters, digits and underscores: v1.0.0.113.zip -> v1_0_0_113
        auto name = info.param.substr( 0, info.param.rfind( '.' ) );
        std::replace( name.begin(), name.end(), '.', '_' );
        return name;
    } );

} // namespace SmileInspectorUiTests
