#include "DentalGeometry/StagingPlanState.h"

#include "DataModel/ToothId.h"
#include "DataModel/ToothPairId.h"

#include <gtest/gtest.h>

#include <vector>

// Every decision both staging searches make goes through these four functions, and one of them once rewarded a search
// for lengthening the plan: the tie-breaker was divided by the stage count, so the same overlaps scored better on a
// longer plan and a whole stage budget went on clearing nothing. The numbers must depend on the collisions alone.

namespace
{

using StagingCollisions::StageCollision;
using StagingPlanState::CollisionSummary;

const DataModel::ToothPairId cUpperPair{ ToothID::fromFdi( 13 ), ToothID::fromFdi( 12 ) };
const DataModel::ToothPairId cOtherUpperPair{ ToothID::fromFdi( 23 ), ToothID::fromFdi( 24 ) };

StageCollision collisionAt( const DataModel::ToothPairId& toothPair, int stage, float depth )
{
    StageCollision collision;
    collision.toothPair = toothPair;
    collision.stage = stage;
    collision.signedDistance = StagingCollisions::collisionThreshold() - depth;
    collision.depth = depth;
    return collision;
}

CollisionSummary summaryOf( int problemTeeth, float maxDepth, float totalDepth )
{
    CollisionSummary summary;
    summary.problemTeeth = problemTeeth;
    summary.maxDepth = maxDepth;
    summary.totalDepth = totalDepth;
    return summary;
}

} // namespace

TEST( SmileInspectorTests_StagingPlanMetric, CountsEachToothOnceHoweverManyStagesItCollidesOn )
{
    const std::vector<StageCollision> collisions{
        collisionAt( cUpperPair, 3, 0.10f ),
        collisionAt( cUpperPair, 4, 0.30f ),
        collisionAt( cUpperPair, 5, 0.20f ),
        collisionAt( cOtherUpperPair, 4, 0.05f ),
    };

    const auto summary = StagingPlanState::summarize( collisions );

    EXPECT_EQ( summary.problemTeeth, 4 );
    EXPECT_FLOAT_EQ( summary.maxDepth, 0.30f );
    EXPECT_FLOAT_EQ( summary.totalDepth, 0.65f );
}

TEST( SmileInspectorTests_StagingPlanMetric, SaysNothingIsWrongWithAnEmptyPlan )
{
    const auto summary = StagingPlanState::summarize( {} );

    EXPECT_EQ( summary.problemTeeth, 0 );
    EXPECT_FLOAT_EQ( summary.maxDepth, 0.f );
    EXPECT_FLOAT_EQ( summary.totalDepth, 0.f );
}

TEST( SmileInspectorTests_StagingPlanMetric, TeethOutweighDepthAndDepthOutweighsTheTotal )
{
    const auto fewerTeethDeeper = summaryOf( 2, 0.40f, 0.80f );
    const auto moreTeethShallower = summaryOf( 6, 0.20f, 0.30f );
    EXPECT_TRUE( StagingPlanState::isBetter( fewerTeethDeeper, moreTeethShallower ) );

    const auto sameTeethShallower = summaryOf( 4, 0.20f, 0.90f );
    const auto sameTeethDeeper = summaryOf( 4, 0.35f, 0.40f );
    EXPECT_TRUE( StagingPlanState::isBetter( sameTeethShallower, sameTeethDeeper ) );

    const auto tiedOnDepthLowerTotal = summaryOf( 4, 0.20f, 0.30f );
    EXPECT_TRUE( StagingPlanState::isBetter( tiedOnDepthLowerTotal, sameTeethShallower ) );
}

TEST( SmileInspectorTests_StagingPlanMetric, IgnoresAGainTooSmallToBeReal )
{
    const auto before = summaryOf( 4, 0.20f, 0.500f );
    const auto hairlineGain = summaryOf( 4, 0.20f, 0.499f );

    EXPECT_FALSE( StagingPlanState::isBetter( hairlineGain, before ) );
    EXPECT_TRUE( StagingPlanState::isBetter( summaryOf( 4, 0.20f, 0.40f ), before ) );
}

// This is the regression: the same overlaps spread over a longer plan must never look like an improvement.
TEST( SmileInspectorTests_StagingPlanMetric, DoesNotRewardLengtheningThePlan )
{
    const std::vector<StageCollision> onAShortPlan{
        collisionAt( cUpperPair, 3, 0.20f ),
        collisionAt( cUpperPair, 4, 0.20f ),
    };
    const std::vector<StageCollision> theSameOnesMuchLater{
        collisionAt( cUpperPair, 30, 0.20f ),
        collisionAt( cUpperPair, 31, 0.20f ),
    };

    const auto shortPlan = StagingPlanState::summarize( onAShortPlan );
    const auto longPlan = StagingPlanState::summarize( theSameOnesMuchLater );

    EXPECT_FALSE( StagingPlanState::isBetter( longPlan, shortPlan ) );
    EXPECT_FALSE( StagingPlanState::isBetter( shortPlan, longPlan ) );
}

TEST( SmileInspectorTests_StagingPlanMetric, AcceptsOnlyWhatTookNoToothIntoACollisionAndDeepenedNothing )
{
    const auto start = summaryOf( 4, 0.30f, 0.90f );

    EXPECT_TRUE( StagingPlanState::isAcceptable( summaryOf( 0, 0.f, 0.f ), start ) );
    EXPECT_TRUE( StagingPlanState::isAcceptable( start, start ) );
    EXPECT_FALSE( StagingPlanState::isAcceptable( summaryOf( 5, 0.30f, 0.90f ), start ) );
    EXPECT_FALSE( StagingPlanState::isAcceptable( summaryOf( 4, 0.31f, 0.90f ), start ) );
    // fewer teeth does not buy a deeper overlap: the button may leave the plan alone, never make it worse
    EXPECT_FALSE( StagingPlanState::isAcceptable( summaryOf( 1, 0.40f, 0.40f ), start ) );
}

TEST( SmileInspectorTests_StagingPlanMetric, TellsARealStepFromAHairlineOne )
{
    const auto before = summaryOf( 4, 0.30f, 0.90f );

    EXPECT_TRUE( StagingPlanState::movesTeethOrDepth( summaryOf( 3, 0.30f, 0.90f ), before ) );
    EXPECT_TRUE( StagingPlanState::movesTeethOrDepth( summaryOf( 4, 0.25f, 0.90f ), before ) );
    EXPECT_FALSE( StagingPlanState::movesTeethOrDepth( summaryOf( 4, 0.30f, 0.10f ), before ) );
}
