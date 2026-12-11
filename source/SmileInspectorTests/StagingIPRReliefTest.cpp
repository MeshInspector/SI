#include "DentalGeometry/StagingCollisionResolve.h"

#include "DataModel/JawPair.h"
#include "DataModel/TeethIPRUtils.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothId.h"
#include "DataModel/ToothStagesUtils.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <optional>
#include <vector>

// Staging cannot always drive teeth apart, and then the smallest IPR that lifts the deepest overlap clear of the
// contact level is what finishes the case. What the relief plan may spend is bounded twice: by what the contact
// still has left of its own allowance, and by the step the IPR editor works in, since a value off that grid is one
// the doctor cannot enter or adjust afterwards.

namespace
{

const DataModel::ToothPairId cUpperPair{ ToothID::fromFdi( 13 ), ToothID::fromFdi( 12 ) };
const DataModel::ToothPairId cOtherUpperPair{ ToothID::fromFdi( 22 ), ToothID::fromFdi( 23 ) };
const DataModel::ToothPairId cLowerPair{ ToothID::fromFdi( 33 ), ToothID::fromFdi( 32 ) };

std::shared_ptr<DataModel::JawPair> makeJawPairWithIPR()
{
    auto jawPair = std::make_shared<DataModel::JawPair>();

    // three separate IPRs on one and the same contact, spread over the plan, on the 0.1 mm grid real strips come in
    TeethIPRUtils::setTeethIPR( 0.2f, *jawPair, cUpperPair, 3 );
    TeethIPRUtils::setTeethIPR( 0.3f, *jawPair, cUpperPair, 7 );
    TeethIPRUtils::setTeethIPR( 0.2f, *jawPair, cUpperPair, 11 );

    TeethIPRUtils::setTeethIPR( 0.1f, *jawPair, cOtherUpperPair, 7 );
    TeethIPRUtils::setTeethIPR( 0.4f, *jawPair, cLowerPair, 7 );

    return jawPair;
}

std::map<int, float> iprStagesOf( const DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId )
{
    const auto& iprData = jawPair.getIPR();
    const auto it = iprData.find( toothPairId );
    return it == iprData.end() ? std::map<int, float>{} : it->second;
}

float totalIPROf( const DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId )
{
    float total = 0.f;
    for ( const auto& [stage, value] : iprStagesOf( jawPair, toothPairId ) )
    {
        total += value;
    }
    return total;
}

float totalIPROfWholeCase( const DataModel::JawPair& jawPair )
{
    float total = 0.f;
    for ( const auto& [toothPairId, iprByStage] : jawPair.getIPR() )
    {
        for ( const auto& [stage, value] : iprByStage )
        {
            total += value;
        }
    }
    return total;
}

// Every IPR must sit on a stage the plan actually reaches: past the end it stops being applied at all.
std::optional<StagingCollisionResolve::IPRReliefStep> reliefStepFor(
    const StagingCollisionResolve::IPRReliefPlan& plan, const DataModel::ToothPairId& toothPairId )
{
    for ( const auto& step : plan.steps )
    {
        if ( step.toothPair == toothPairId )
        {
            return step;
        }
    }
    return std::nullopt;
}

} // namespace

TEST( SmileInspectorTests_StagingIPRRelief, TakesTheDeepestOverlapOfEachContactAndRoundsItUp )
{
    const auto jawPair = std::make_shared<DataModel::JawPair>();
    const std::vector<StagingCollisions::StageCollision> collisions{
        { cUpperPair, 9, -0.18f, 0.03f },
        { cUpperPair, 10, -0.17f, 0.02f },
        { cLowerPair, 4, -0.32f, 0.17f },
    };

    const auto plan = StagingCollisionResolve::planIPRRelief( jawPair, collisions, 5.f, 0.1f );

    ASSERT_EQ( plan.steps.size(), 2u );
    const auto upperStep = reliefStepFor( plan, cUpperPair );
    ASSERT_TRUE( upperStep );
    EXPECT_FLOAT_EQ( upperStep->value, 0.1f );
    const auto lowerStep = reliefStepFor( plan, cLowerPair );
    ASSERT_TRUE( lowerStep );
    EXPECT_FLOAT_EQ( lowerStep->value, 0.2f );
    EXPECT_FLOAT_EQ( plan.totalValue, 0.3f );
    EXPECT_EQ( plan.shortOfNeedCount, 0 );
}

TEST( SmileInspectorTests_StagingIPRRelief, PlansTheIPROnTheStageWhereTheContactFirstCollides )
{
    const auto jawPair = std::make_shared<DataModel::JawPair>();
    const std::vector<StagingCollisions::StageCollision> collisions{
        { cUpperPair, 11, -0.20f, 0.05f },
        { cUpperPair, 7, -0.16f, 0.01f },
        { cUpperPair, 9, -0.22f, 0.07f },
    };

    const auto plan = StagingCollisionResolve::planIPRRelief( jawPair, collisions, 5.f, 0.1f );

    ASSERT_EQ( plan.steps.size(), 1u );
    EXPECT_EQ( plan.steps.front().stage, 7 );
    EXPECT_FLOAT_EQ( plan.steps.front().value, 0.1f );
}

TEST( SmileInspectorTests_StagingIPRRelief, NeverTakesAContactPastItsLimit )
{
    const auto jawPair = makeJawPairWithIPR(); // 0.7 mm already planned on the upper pair
    const std::vector<StagingCollisions::StageCollision> collisions{ { cUpperPair, 5, -0.25f, 0.10f } };

    const auto plan = StagingCollisionResolve::planIPRRelief( jawPair, collisions, 0.7f, 0.1f );

    // the contact is at its limit already, so nothing can be planned however much it needs
    EXPECT_TRUE( plan.steps.empty() );
    EXPECT_EQ( plan.shortOfNeedCount, 1 );
}

TEST( SmileInspectorTests_StagingIPRRelief, SpendsWhatTheAllowanceAffordsWhenItCannotCoverTheWholeNeed )
{
    const auto jawPair = makeJawPairWithIPR(); // 0.7 mm already planned on the upper pair
    const std::vector<StagingCollisions::StageCollision> collisions{ { cUpperPair, 5, -0.45f, 0.30f } };

    const auto plan = StagingCollisionResolve::planIPRRelief( jawPair, collisions, 1.0f, 0.1f );

    // 0.4 mm would clear the need, 0.3 mm is all the allowance has left, and that is what is spent
    ASSERT_EQ( plan.steps.size(), 1u );
    EXPECT_NEAR( plan.steps.front().value, 0.3f, 1e-5f );
    EXPECT_EQ( plan.shortOfNeedCount, 1 );
}

TEST( SmileInspectorTests_StagingIPRRelief, ClearsAnOverlapThatAlreadySitsOnTheStepGrid )
{
    const auto jawPair = std::make_shared<DataModel::JawPair>();
    const std::vector<StagingCollisions::StageCollision> collisions{ { cUpperPair, 5, -0.35f, 0.20f } };

    const auto plan = StagingCollisionResolve::planIPRRelief( jawPair, collisions, 5.f, 0.1f );

    ASSERT_EQ( plan.steps.size(), 1u );
    EXPECT_GT( plan.steps.front().value, 0.2f );
    EXPECT_NEAR( plan.steps.front().value, 0.3f, 1e-5f );
}

TEST( SmileInspectorTests_StagingIPRRelief, ApplyingItPutsTheValueOnTheFirstStageOfThePlan )
{
    const auto jawPair = makeJawPairWithIPR();
    const float upperBefore = totalIPROf( *jawPair, cUpperPair );
    const float caseBefore = totalIPROfWholeCase( *jawPair );
    const std::vector<StagingCollisions::StageCollision> collisions{ { cUpperPair, 5, -0.25f, 0.10f } };

    const auto plan = StagingCollisionResolve::planIPRRelief( jawPair, collisions, 5.f, 0.1f );
    ASSERT_EQ( plan.steps.size(), 1u );
    const float planned = plan.steps.front().value;
    StagingCollisionResolve::applyIPRReliefAtPlanStart( jawPair, plan );

    EXPECT_NEAR( totalIPROf( *jawPair, cUpperPair ), upperBefore + planned, 1e-5f );
    EXPECT_NEAR( totalIPROfWholeCase( *jawPair ), caseBefore + planned, 1e-5f );
    EXPECT_TRUE( iprStagesOf( *jawPair, cUpperPair ).contains( 0 ) );
}
