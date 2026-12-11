#include "SiUiTest.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/ToothStages.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <cmath>
#include <optional>

// A cloned setup is a setup of its own: the arch tools used on the clone move its teeth, and the setup it was cloned
// from keeps the positions it had.

namespace SmileInspectorUiTests
{

namespace
{

constexpr auto cMatchedCase = "4_Matched.zip";
const auto cTooth = ToothID::fromFdi( 16 ); // upper, as the arch tools are used on the upper jaw

// The final transform of the tooth in the setup, if both are there. Main thread only.
std::optional<MR::AffineXf3f> finalXf( int setup )
{
    const auto& jawPairs = DataModel::Case::instance().getJawPairs();
    if ( setup >= int( jawPairs.size() ) )
        return {};
    const auto tooth = DataModel::getTooth( jawPairs[setup], cTooth );
    if ( !tooth )
        return {};
    return tooth->getStages().getFinalXf();
}

float distance( const MR::AffineXf3f& a, const MR::AffineXf3f& b )
{
    float sum = ( a.b - b.b ).lengthSq();
    for ( int r = 0; r < 3; ++r )
        sum += ( a.A[r] - b.A[r] ).lengthSq();
    return std::sqrt( sum );
}

} // namespace

class Setups : public SiUiTest
{};

TEST_F( Setups, ArchToolsOnAClonedSetupLeaveTheFirstOneAlone )
{
    const auto source = testCasesDir() / cMatchedCase;
    ASSERT_TRUE( std::filesystem::is_regular_file( source ) ) << PathUtils::pathToString( source ) << " is not there";

    const MR::UniqueTemporaryFolder temp;
    ASSERT_TRUE( temp ) << "no temporary folder";
    const auto savedCase = temp / cMatchedCase;

    ASSERT_TRUE( openCaseLocal( source ) );
    std::optional<MR::AffineXf3f> before;
    runOnGui( [&] { before = finalXf( 0 ); } );
    ASSERT_TRUE( before ) << "the case has no tooth 16";

    // clone the setup, go to the clone, and use the arch tools on its upper jaw
    ASSERT_TRUE( press( { "Ribbon", "Setups" } ) );
    ASSERT_TRUE( waitForEntry( { "Setups" } ) );
    ASSERT_TRUE( press( { "Setups", "##Clone current setup" } ) );
    ASSERT_TRUE( waitForProgressBar() );
    ASSERT_TRUE( waitForEntry( { "Setups", "##Setup 2" } ) );
    ASSERT_TRUE( press( { "Setups", "##Setup 2" } ) );
    ASSERT_TRUE( waitForProgressBar() );

    ASSERT_TRUE( press( { "Ribbon", "Final Position" } ) );
    ASSERT_TRUE( waitForEntry( { "Final Position" } ) );
    ASSERT_TRUE( press( { "Final Position", "##Upper jaw" } ) );
    ASSERT_TRUE( press( { "Final Position", "##Arch" } ) );
    ASSERT_TRUE( press( { "Final Position", "##Align rotations" } ) );
    ASSERT_TRUE( press( { "Final Position", "##Translate to arch" } ) );
    ASSERT_TRUE( waitForProgressBar() );
    ASSERT_TRUE( press( { "Ribbon", "Final Position" } ) );

    ASSERT_TRUE( saveCaseAs( savedCase ) );
    ASSERT_TRUE( closeCase() );
    ASSERT_TRUE( openCaseLocal( savedCase ) );

    int setups = 0;
    std::optional<MR::AffineXf3f> first, second;
    runOnGui(
        [&]
        {
            setups = int( DataModel::Case::instance().getJawPairs().size() );
            first = finalXf( 0 );
            second = finalXf( 1 );
        } );
    ASSERT_EQ( setups, 2 ) << "the saved case has not the setup and its clone";
    ASSERT_TRUE( first && second ) << "tooth 16 is missing from a setup";

    EXPECT_NE( first->A, second->A ) << "tooth 16 has the same rotation in both setups";
    EXPECT_NE( first->b, second->b ) << "tooth 16 has the same translation in both setups";
    // the arch tools moved the clone, not the setup it came from
    EXPECT_LT( distance( *first, *before ), 1e-5f ) << "tooth 16 moved in the first setup";
}

} // namespace SmileInspectorUiTests
