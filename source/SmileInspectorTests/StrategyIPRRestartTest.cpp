#include "DataModel/JawPair.h"
#include "DataModel/TeethIPRUtils.h"
#include "DataModel/ToothId.h"

#include <gtest/gtest.h>

// Applying a strategy rewrites every tooth's motion, so the stages the IPR sat on mean nothing any more. What happens
// to it then is `clinical.Staging.iprOnStrategyApply`: the values move to the first stages of the new plan keeping
// their order, or merge into one on stage 0, or go away. The fixture puts several IPRs on one and the same contact on
// purpose: that is the case an implementation keeping one value per contact would get wrong.

namespace
{

using Mode = TeethIPRUtils::IPROnStrategyApply;

const DataModel::ToothPairId cUpperPair{ ToothID::fromFdi( 13 ), ToothID::fromFdi( 12 ) };
const DataModel::ToothPairId cOtherUpperPair{ ToothID::fromFdi( 22 ), ToothID::fromFdi( 23 ) };
const DataModel::ToothPairId cLowerPair{ ToothID::fromFdi( 33 ), ToothID::fromFdi( 32 ) };

std::shared_ptr<DataModel::JawPair> makeJawPairWithIPR()
{
    auto jawPair = std::make_shared<DataModel::JawPair>();

    TeethIPRUtils::setTeethIPR( 0.2f, *jawPair, cUpperPair, 3 );
    TeethIPRUtils::setTeethIPR( 0.3f, *jawPair, cUpperPair, 7 );
    TeethIPRUtils::setTeethIPR( 0.25f, *jawPair, cUpperPair, 11 );

    TeethIPRUtils::setTeethIPR( 0.15f, *jawPair, cOtherUpperPair, 7 );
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

} // namespace

TEST( SmileInspectorTests_StrategyIPRRestart, MoveToPlanStartPutsEveryIPROnTheFirstStagesInOrder )
{
    const auto jawPair = makeJawPairWithIPR();
    const float totalBefore = totalIPROf( *jawPair, cUpperPair );

    TeethIPRUtils::rearrangeIPRForNewPlan( *jawPair, JawType::Upper, Mode::MoveToPlanStart );

    const std::map<int, float> expected{ { 0, 0.2f }, { 1, 0.3f }, { 2, 0.25f } };
    EXPECT_EQ( iprStagesOf( *jawPair, cUpperPair ), expected );
    EXPECT_EQ( iprStagesOf( *jawPair, cOtherUpperPair ), ( std::map<int, float>{ { 0, 0.15f } } ) );
    EXPECT_FLOAT_EQ( totalIPROf( *jawPair, cUpperPair ), totalBefore );
}

TEST( SmileInspectorTests_StrategyIPRRestart, MergeOnFirstStagePutsTheWholeTotalOnStageZero )
{
    const auto jawPair = makeJawPairWithIPR();
    const float totalBefore = totalIPROf( *jawPair, cUpperPair );

    TeethIPRUtils::rearrangeIPRForNewPlan( *jawPair, JawType::Upper, Mode::MergeOnFirstStage );

    const auto upperStages = iprStagesOf( *jawPair, cUpperPair );
    ASSERT_EQ( upperStages.size(), 1u );
    EXPECT_EQ( upperStages.begin()->first, 0 );
    EXPECT_FLOAT_EQ( upperStages.begin()->second, totalBefore );
    EXPECT_EQ( iprStagesOf( *jawPair, cOtherUpperPair ), ( std::map<int, float>{ { 0, 0.15f } } ) );
}

TEST( SmileInspectorTests_StrategyIPRRestart, RemoveDropsEveryIPROfTheJaw )
{
    const auto jawPair = makeJawPairWithIPR();

    TeethIPRUtils::rearrangeIPRForNewPlan( *jawPair, JawType::Upper, Mode::Remove );

    EXPECT_TRUE( iprStagesOf( *jawPair, cUpperPair ).empty() );
    EXPECT_TRUE( iprStagesOf( *jawPair, cOtherUpperPair ).empty() );
    EXPECT_FALSE( jawPair->getIPR().contains( cUpperPair ) );
}

TEST( SmileInspectorTests_StrategyIPRRestart, LeavesTheOtherJawAlone )
{
    for ( const auto mode : { Mode::MoveToPlanStart, Mode::MergeOnFirstStage, Mode::Remove } )
    {
        const auto jawPair = makeJawPairWithIPR();
        const auto lowerBefore = iprStagesOf( *jawPair, cLowerPair );

        TeethIPRUtils::rearrangeIPRForNewPlan( *jawPair, JawType::Upper, mode );

        EXPECT_EQ( iprStagesOf( *jawPair, cLowerPair ), lowerBefore );
    }
}

TEST( SmileInspectorTests_StrategyIPRRestart, IsIdempotent )
{
    for ( const auto mode : { Mode::MoveToPlanStart, Mode::MergeOnFirstStage, Mode::Remove } )
    {
        const auto jawPair = makeJawPairWithIPR();
        TeethIPRUtils::rearrangeIPRForNewPlan( *jawPair, JawType::Upper, mode );
        const auto once = jawPair->getIPR();

        TeethIPRUtils::rearrangeIPRForNewPlan( *jawPair, JawType::Upper, mode );

        EXPECT_EQ( jawPair->getIPR(), once );
    }
}
