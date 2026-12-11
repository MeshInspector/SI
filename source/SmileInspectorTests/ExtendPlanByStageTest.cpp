#include "DataModel/DataModelUtils.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/Teeth.h"
#include "DataModel/TeethIPRUtils.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothId.h"
#include "DataModel/ToothStagesUtils.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <memory>
#include <vector>

namespace
{

const DataModel::ToothPairId cUpperPair{ ToothID::fromFdi( 13 ), ToothID::fromFdi( 12 ) };
const DataModel::ToothPairId cOtherUpperPair{ ToothID::fromFdi( 22 ), ToothID::fromFdi( 23 ) };
const DataModel::ToothPairId cLowerPair{ ToothID::fromFdi( 33 ), ToothID::fromFdi( 32 ) };

constexpr int cLastStageOfPlan = 12;
const std::vector<int> cUpperFdis{ 13, 12, 22, 23 };
const std::vector<int> cLowerFdis{ 33, 32 };

void addJawWithTeeth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, const std::vector<int>& fdis )
{
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( jawType );
    auto teethTree = std::make_shared<DataModel::Teeth>();
    jaw->addChild( teethTree );
    jawPair->addChild( jaw );

    for ( const int fdi : fdis )
    {
        auto tooth = std::make_shared<DataModel::Tooth>();
        tooth->setToothID( ToothID::fromFdi( fdi ) );
        // a plan to walk, so an inserted stage has somewhere to land
        tooth->getStages().initStages();
        tooth->getStages().moveKeyPoint( 1, cLastStageOfPlan );
        teethTree->addChild( tooth );
    }
}

std::shared_ptr<DataModel::JawPair> makeJawPairWithIPR()
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    addJawWithTeeth( jawPair, JawType::Upper, cUpperFdis );
    addJawWithTeeth( jawPair, JawType::Lower, cLowerFdis );

    // three separate IPRs on one and the same contact, spread over the plan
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

std::vector<float> iprValuesOf( const DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId )
{
    std::vector<float> values;
    for ( const auto& [stage, value] : iprStagesOf( jawPair, toothPairId ) )
    {
        values.push_back( value );
    }
    std::sort( values.begin(), values.end() );
    return values;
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

void expectEveryIPRInsideThePlan( const DataModel::JawPair& jawPair, int lastStageOfPlan )
{
    for ( const auto& [toothPairId, iprByStage] : jawPair.getIPR() )
    {
        for ( const auto& [stage, value] : iprByStage )
        {
            EXPECT_LE( stage, lastStageOfPlan ) << "IPR of " << toothPairId.toothId.fdi() << "-"
                                                << toothPairId.nextToothId.fdi() << " fell past the end of the plan";
        }
    }
}

int finalStageOfTooth( const std::shared_ptr<DataModel::JawPair>& jawPair, int fdi )
{
    const auto tooth = DataModel::getTooth( jawPair, ToothID::fromFdi( fdi ) );
    return tooth ? tooth->getStages().getFinalStageIndex() : -1;
}

int initialStageOfTooth( const std::shared_ptr<DataModel::JawPair>& jawPair, int fdi )
{
    const auto tooth = DataModel::getTooth( jawPair, ToothID::fromFdi( fdi ) );
    return tooth ? tooth->getStages().getInitialStageIndex() : -1;
}

} // namespace

TEST( SmileInspectorTests_ExtendPlanByStage, KeepsEveryIPROfTheContact )
{
    const auto jawPair = makeJawPairWithIPR();
    const auto valuesBefore = iprValuesOf( *jawPair, cUpperPair );
    const float totalBefore = totalIPROf( *jawPair, cUpperPair );

    DataModel::extendPlanByStage( jawPair, JawType::Upper, 5 );

    EXPECT_EQ( iprValuesOf( *jawPair, cUpperPair ), valuesBefore );
    EXPECT_FLOAT_EQ( totalIPROf( *jawPair, cUpperPair ), totalBefore );
    expectEveryIPRInsideThePlan( *jawPair, cLastStageOfPlan + 1 );
}

TEST( SmileInspectorTests_ExtendPlanByStage, MovesOnlyTheIPRFromTheInsertedStageOnwards )
{
    const auto jawPair = makeJawPairWithIPR();

    DataModel::extendPlanByStage( jawPair, JawType::Upper, 5 );

    const auto stages = iprStagesOf( *jawPair, cUpperPair );
    ASSERT_EQ( stages.size(), 3u );
    // 3 sits before the inserted stage and stays; 7 and 11 sit after it and move along with the plan
    EXPECT_TRUE( stages.contains( 3 ) );
    EXPECT_TRUE( stages.contains( 8 ) );
    EXPECT_TRUE( stages.contains( 12 ) );
}

TEST( SmileInspectorTests_ExtendPlanByStage, ExtendingBeforeEveryIPRKeepsThemAll )
{
    const auto jawPair = makeJawPairWithIPR();
    const float totalBefore = totalIPROf( *jawPair, cUpperPair );

    DataModel::extendPlanByStage( jawPair, JawType::Upper, 1 );

    EXPECT_EQ( iprStagesOf( *jawPair, cUpperPair ).size(), 3u );
    EXPECT_FLOAT_EQ( totalIPROf( *jawPair, cUpperPair ), totalBefore );
}

// Inserting at stage 0 would shift the initial key point off it and leave the tooth with no position there
TEST( SmileInspectorTests_ExtendPlanByStage, ExtendingAtStageZeroChangesNothing )
{
    const auto jawPair = makeJawPairWithIPR();
    const auto stagesBefore = iprStagesOf( *jawPair, cUpperPair );

    DataModel::extendPlanByStage( jawPair, JawType::Upper, 0 );

    EXPECT_EQ( iprStagesOf( *jawPair, cUpperPair ), stagesBefore );
    for ( const int fdi : cUpperFdis )
    {
        EXPECT_EQ( initialStageOfTooth( jawPair, fdi ), 0 ) << "upper tooth " << fdi;
        EXPECT_EQ( finalStageOfTooth( jawPair, fdi ), cLastStageOfPlan ) << "upper tooth " << fdi;
    }
}

// `shiftTeethIPR` can be told to leave the IPR standing exactly on the inserted stage behind; here it must not
TEST( SmileInspectorTests_ExtendPlanByStage, MovesTheIPRStandingOnTheInsertedStage )
{
    const auto jawPair = makeJawPairWithIPR();

    DataModel::extendPlanByStage( jawPair, JawType::Upper, 7 );

    const auto stages = iprStagesOf( *jawPair, cUpperPair );
    ASSERT_EQ( stages.size(), 3u );
    EXPECT_TRUE( stages.contains( 3 ) );
    EXPECT_TRUE( stages.contains( 8 ) );
    EXPECT_TRUE( stages.contains( 12 ) );
    EXPECT_TRUE( iprStagesOf( *jawPair, cOtherUpperPair ).contains( 8 ) );
}

TEST( SmileInspectorTests_ExtendPlanByStage, ExtendingAfterEveryIPRKeepsThemAll )
{
    const auto jawPair = makeJawPairWithIPR();
    const auto stagesBefore = iprStagesOf( *jawPair, cUpperPair );

    DataModel::extendPlanByStage( jawPair, JawType::Upper, cLastStageOfPlan );

    EXPECT_EQ( iprStagesOf( *jawPair, cUpperPair ), stagesBefore );
}

// Past the last stage there is no key point to shift, so the plan does not grow and the caller gets no room
TEST( SmileInspectorTests_ExtendPlanByStage, ExtendingPastTheLastStageChangesNothing )
{
    const auto jawPair = makeJawPairWithIPR();
    const auto stagesBefore = iprStagesOf( *jawPair, cUpperPair );

    DataModel::extendPlanByStage( jawPair, JawType::Upper, cLastStageOfPlan + 1 );

    EXPECT_EQ( iprStagesOf( *jawPair, cUpperPair ), stagesBefore );
    for ( const int fdi : cUpperFdis )
    {
        EXPECT_EQ( finalStageOfTooth( jawPair, fdi ), cLastStageOfPlan ) << "upper tooth " << fdi;
    }
}

TEST( SmileInspectorTests_ExtendPlanByStage, SpendingAWholeStageBudgetNeverLosesIPR )
{
    const auto jawPair = makeJawPairWithIPR();
    const float totalBefore = totalIPROfWholeCase( *jawPair );

    constexpr int cStageBudget = 15;
    for ( int spent = 0; spent < cStageBudget; ++spent )
    {
        DataModel::extendPlanByStage( jawPair, JawType::Upper, 5 );
    }

    EXPECT_EQ( iprStagesOf( *jawPair, cUpperPair ).size(), 3u );
    EXPECT_FLOAT_EQ( totalIPROfWholeCase( *jawPair ), totalBefore );
    expectEveryIPRInsideThePlan( *jawPair, cLastStageOfPlan + cStageBudget );
}

TEST( SmileInspectorTests_ExtendPlanByStage, ExtendingOneJawLeavesTheOtherUntouched )
{
    const auto jawPair = makeJawPairWithIPR();
    const auto lowerStagesBefore = iprStagesOf( *jawPair, cLowerPair );
    const int lowerFinalBefore = finalStageOfTooth( jawPair, 33 );

    DataModel::extendPlanByStage( jawPair, JawType::Upper, 5 );

    EXPECT_EQ( iprStagesOf( *jawPair, cLowerPair ), lowerStagesBefore );
    EXPECT_EQ( finalStageOfTooth( jawPair, 33 ), lowerFinalBefore );
}

TEST( SmileInspectorTests_ExtendPlanByStage, KeepsTheTotalOfTheWholeCase )
{
    const auto jawPair = makeJawPairWithIPR();
    const float caseTotalBefore = totalIPROfWholeCase( *jawPair );

    DataModel::extendPlanByStage( jawPair, JawType::Upper, 5 );
    DataModel::extendPlanByStage( jawPair, JawType::Lower, 2 );

    EXPECT_FLOAT_EQ( totalIPROfWholeCase( *jawPair ), caseTotalBefore );
    EXPECT_EQ( iprValuesOf( *jawPair, cUpperPair ).size(), 3u );
    EXPECT_EQ( iprValuesOf( *jawPair, cOtherUpperPair ).size(), 1u );
    EXPECT_EQ( iprValuesOf( *jawPair, cLowerPair ).size(), 1u );
    expectEveryIPRInsideThePlan( *jawPair, cLastStageOfPlan + 1 );
}

// The other half: the stage has to appear in the teeth too, or the plan the IPR was moved along has not grown.
TEST( SmileInspectorTests_ExtendPlanByStage, MakesEveryToothOfTheJawOneStageLonger )
{
    const auto jawPair = makeJawPairWithIPR();

    DataModel::extendPlanByStage( jawPair, JawType::Upper, 5 );

    for ( const int fdi : cUpperFdis )
    {
        EXPECT_EQ( finalStageOfTooth( jawPair, fdi ), cLastStageOfPlan + 1 ) << "upper tooth " << fdi;
    }
    for ( const int fdi : cLowerFdis )
    {
        EXPECT_EQ( finalStageOfTooth( jawPair, fdi ), cLastStageOfPlan ) << "lower tooth " << fdi;
    }
}
