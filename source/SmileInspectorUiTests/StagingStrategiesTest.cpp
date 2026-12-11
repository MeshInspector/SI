#include "CaseChecks.h"
#include "SiUiTest.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/ToothStages.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <algorithm>
#include <cctype>

// A staging strategy applied in the Staging dialog gives the lower jaw the number of stages it is known to give, and
// the case saved after it is sound.

namespace SmileInspectorUiTests
{

namespace
{

constexpr auto cStagingCase = "Before_Staging.zip";

struct Strategy
{
    std::string name; // as the Strategy combo lists it
    int upperStages = 0;
    int lowerStages = 0;
};

// The highest last stage over the teeth of the jaw: the number of stages it has. Main thread only.
int stagesOf( JawType jaw )
{
    int stages = 0;
    for ( auto&& entry : DataModel::getTeeth( DataModel::Case::instance().getJawPair( 0 ), jaw ) )
        if ( const auto& keyPoints = entry.value()->getStages(); !keyPoints.empty() )
            stages = std::max( stages, std::prev( keyPoints.end() )->first );
    return stages;
}

} // namespace

class StagingStrategies : public SiUiTest, public ::testing::WithParamInterface<Strategy>
{};

TEST_P( StagingStrategies, AppliedToTheLowerJaw )
{
    const auto& strategy = GetParam();
    const auto source = testCasesDir() / cStagingCase;
    ASSERT_TRUE( std::filesystem::is_regular_file( source ) ) << PathUtils::pathToString( source ) << " is not there";

    const MR::UniqueTemporaryFolder temp;
    ASSERT_TRUE( temp ) << "no temporary folder";
    const auto savedCase = temp / cStagingCase;

    ASSERT_TRUE( openCaseLocal( source ) );

    ASSERT_TRUE( press( { "Ribbon", "Staging" } ) );
    ASSERT_TRUE( waitForEntry( { "Staging" } ) );
    ASSERT_TRUE( press( { "Staging", "##Lower jaw" } ) );
    ASSERT_TRUE( write( { "Staging", "Strategy" }, strategy.name ) );
    ASSERT_TRUE( press( { "Staging", "Apply##ApplyStrategy_StagingPlugin" } ) );
    ASSERT_TRUE( waitForProgressBar() );
    ASSERT_TRUE( press( { "Ribbon", "Staging" } ) );

    ASSERT_TRUE( saveCaseAs( savedCase ) );
    ASSERT_TRUE( closeCase() );

    for ( const auto& error : checkSavedCaseFiles( savedCase, temp / "saved_case" ) )
        ADD_FAILURE() << error;

    // the data model of the saved case opened again
    ASSERT_TRUE( openCaseLocal( savedCase ) );
    std::vector<std::string> errors;
    int upper = 0, lower = 0;
    runOnGui(
        [&]
        {
            errors = checkOpenCase();
            upper = stagesOf( JawType::Upper );
            lower = stagesOf( JawType::Lower );
        } );
    for ( const auto& error : errors )
        ADD_FAILURE() << error;
    EXPECT_EQ( upper, strategy.upperStages ) << "the stages of the upper jaw";
    EXPECT_EQ( lower, strategy.lowerStages ) << "the stages of the lower jaw";
}

INSTANTIATE_TEST_SUITE_P(
    Lower, StagingStrategies,
    ::testing::Values(
        Strategy{ "Simple", 4, 10 }, Strategy{ "Distalization 1/2", 4, 23 }, Strategy{ "Distalization 1/3", 4, 22 },
        Strategy{ "Frog Distalization", 4, 20 } ),
    []( const auto& info )
    {
        // test names allow only letters, digits and underscores: Distalization 1/2 -> Distalization_1_2
        auto name = info.param.name;
        std::replace_if( name.begin(), name.end(), []( char c ) { return !std::isalnum( (unsigned char)c ); }, '_' );
        return name;
    } );

} // namespace SmileInspectorUiTests
