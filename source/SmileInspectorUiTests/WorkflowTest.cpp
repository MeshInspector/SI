#include "CaseChecks.h"
#include "SiUiTest.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/ToothStages.h"

#include <algorithm>
#include <map>

// A segmented case goes through the steps of the workflow, and each step leaves what it is for.

namespace SmileInspectorUiTests
{

namespace
{

constexpr auto cSegmentedCase = "3_Segmented.zip";

UiPath matching( const std::string& name )
{
    return { "Matching", name };
}

UiPath finalPosition( const std::string& name )
{
    return { "Final Position", name };
}

struct Teeth
{
    int count = 0; // in the first setup
    int moved = 0; // whose final position is not the initial one
    int stages = 0; // the highest last stage over them
};

// Main thread only.
Teeth teethOfTheCase()
{
    Teeth teeth;
    const auto& theCase = DataModel::Case::instance();
    if ( !theCase.hasJawPairs() )
        return teeth;
    for ( auto&& entry : DataModel::getTeeth( theCase.getJawPair( 0 ) ) )
    {
        const auto& stages = entry.value()->getStages();
        ++teeth.count;
        if ( stages.getFinalXf() != stages.getInitialXf() )
            ++teeth.moved;
        if ( !stages.empty() )
            teeth.stages = std::max( teeth.stages, std::prev( stages.end() )->first );
    }
    return teeth;
}

// Where each tooth of the first setup is, by its box in the world. Main thread only.
std::map<int, MR::Box3f> teethBoxes()
{
    std::map<int, MR::Box3f> boxes;
    const auto& theCase = DataModel::Case::instance();
    if ( !theCase.hasJawPairs() )
        return boxes;
    for ( auto&& entry : DataModel::getTeeth( theCase.getJawPair( 0 ) ) )
        boxes[entry.id().fdi()] = entry.value()->getWorldBox();
    return boxes;
}

// The farthest a corner of the box of a tooth went between the two, over the teeth both have.
float farthestShift( const std::map<int, MR::Box3f>& a, const std::map<int, MR::Box3f>& b )
{
    float shift = 0;
    for ( const auto& [fdi, box] : a )
        if ( const auto it = b.find( fdi ); it != b.end() )
            shift = std::max( { shift, ( box.min - it->second.min ).length(), ( box.max - it->second.max ).length() } );
    return shift;
}

} // namespace

class Workflow : public SiUiTest
{
protected:
    Teeth teeth()
    {
        Teeth result;
        runOnGui( [&result] { result = teethOfTheCase(); } );
        return result;
    }

    std::map<int, MR::Box3f> boxes()
    {
        std::map<int, MR::Box3f> result;
        runOnGui( [&result] { result = teethBoxes(); } );
        return result;
    }

    // Opens the segmented case and runs the tools of Matching on it, from the Advanced tab, where the tools beyond
    // matching itself are. Check HasFatalFailure after.
    void matchTheSegmentedCase()
    {
        const auto source = testCasesDir() / cSegmentedCase;
        ASSERT_TRUE( std::filesystem::is_regular_file( source ) )
            << PathUtils::pathToString( source ) << " is not there";
        ASSERT_TRUE( openCaseLocal( source ) );

        ASSERT_TRUE( press( { "Ribbon", "Matching" } ) );
        ASSERT_TRUE( waitForEntry( { "Matching" } ) );
        ASSERT_TRUE( waitForProgressBar() );
        ASSERT_TRUE( write( matching( "Advanced" ), std::int64_t( 1 ) ) );
        for ( const auto& tool :
              { "##Fix Intersections##MatchTeethPlugin", "##Fit##MatchTeethPlugin",
                "##Fix Self-Intersections##MatchTeethPlugin" } )
        {
            ASSERT_TRUE( waitForEntry( matching( tool ) ) );
            ASSERT_TRUE( press( matching( tool ), std::chrono::minutes( 1 ) ) );
            ASSERT_TRUE( waitForProgressBar() );
        }
    }
};

// The tools of Matching, then Reset, which takes every tooth back to the library one and drops the fit.
TEST_F( Workflow, MatchingToolsThenReset )
{
    matchTheSegmentedCase();
    ASSERT_FALSE( HasFatalFailure() );
    const auto fitted = boxes();
    ASSERT_FALSE( fitted.empty() ) << "matching left the case without teeth";

    ASSERT_TRUE( press( matching( "Reset##MatchTeethPlugin" ), std::chrono::minutes( 1 ) ) );
    ASSERT_TRUE( waitForProgressBar() );
    const auto reset = boxes();

    EXPECT_EQ( reset.size(), fitted.size() ) << "Reset changed the number of teeth";
    const float shift = farthestShift( fitted, reset );
    Logs::info( "UI test: Reset moved a corner of a tooth box by {} mm at most", shift );
    EXPECT_GT( shift, 0.01f ) << "Reset left every tooth where the fit put it";
}

TEST_F( Workflow, FromSegmentedToStaging )
{
    matchTheSegmentedCase();
    ASSERT_FALSE( HasFatalFailure() );
    const auto matched = teeth();
    EXPECT_GT( matched.count, 0 ) << "matching left the case without teeth";

    // Final Position: redistribute, then the arch tools on the upper jaw - the arch belongs to one jaw
    ASSERT_TRUE( press( { "Ribbon", "Next" } ) );
    ASSERT_TRUE( waitForProgressBar() );
    ASSERT_TRUE( waitForEntry( { "Final Position" } ) );
    for ( const auto& tool :
          { "##Redistribute##FinalPosPlugin", "##Upper jaw", "##Arch", "##Align rotations", "##Translate to arch" } )
        ASSERT_TRUE( press( finalPosition( tool ) ) );
    ASSERT_TRUE( waitForProgressBar() );
    const auto positioned = teeth();
    EXPECT_EQ( positioned.count, matched.count ) << "Final Position changed the number of teeth";
    EXPECT_GT( positioned.moved, 0 ) << "the tools of Final Position moved no tooth";

    // Staging: built from the final positions
    ASSERT_TRUE( press( { "Ribbon", "Next" } ) );
    ASSERT_TRUE( waitForProgressBar() );
    ASSERT_TRUE( waitForEntry( { "Staging" } ) );
    if ( waitForEntry( { "Staging", "Ok" }, std::chrono::seconds( 5 ) ) )
        ASSERT_TRUE( press( { "Staging", "Ok" } ) );
    EXPECT_GT( teeth().stages, 1 ) << "Staging made no stages between the initial and the final positions";

    std::vector<std::string> errors;
    runOnGui( [&errors] { errors = checkOpenCase(); } );
    for ( const auto& error : errors )
        ADD_FAILURE() << error;
}

} // namespace SmileInspectorUiTests
