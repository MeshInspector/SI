#include "DentalGeometry/StagingPlanState.h"

#include "DataModel/ToothStages.h"

#include "Geometry/XfUtils.h"

#include <gtest/gtest.h>

#include <vector>

// A wait is a run of key points with one and the same pose. The searches write one wherever their pace changes,
// which can split a single wait into several sections; the table hides only the first section of a plan that
// carries no motion, so every further one shows up as a grey bar. Collapsing a run to its ends changes no pose.

namespace
{

constexpr int cFinalStage = 43;

DataModel::StagingKeyPoint keyPointOf( const MR::AffineXf3f& xf, DataModel::StagingKeyPointOrigin origin )
{
    return DataModel::StagingKeyPoint::withOrigin( xf, origin );
}

MR::AffineXf3f shiftedBy( float millimetres )
{
    return MR::AffineXf3f::translation( MR::Vector3f{ millimetres, 0.f, 0.f } );
}

DataModel::ToothStages planOfLength( int finalStage )
{
    DataModel::ToothStages stages;
    stages.initStages();
    stages.moveKeyPoint( 1, finalStage );
    auto finalKeyPoint = stages.getKeyPoint( finalStage );
    finalKeyPoint.xf = shiftedBy( 5.f );
    stages.setKeyPoint( finalStage, finalKeyPoint );
    return stages;
}

std::vector<int> stagesWithKeyPoints( const DataModel::ToothStages& stages )
{
    std::vector<int> result;
    for ( const auto& [stage, keyPoint] : stages )
    {
        result.push_back( stage );
    }
    return result;
}

} // namespace

TEST( SmileInspectorTests_CollapseWaits, AWaitSplitThreeTimesBecomesOneSection )
{
    auto stages = planOfLength( cFinalStage );
    const MR::AffineXf3f initialXf = stages.getInitialXf();
    for ( const int stage : { 13, 29, 31 } )
    {
        stages.setKeyPoint( stage, keyPointOf( initialXf, DataModel::StagingKeyPointOrigin::Planner ) );
    }

    StagingPlanState::collapseWaits( stages, DataModel::StagingKeyPointOrigin::Planner );

    EXPECT_EQ( stagesWithKeyPoints( stages ), ( std::vector<int>{ 0, 31, cFinalStage } ) );
    EXPECT_TRUE(
        XfUtils::closeEnough( stages.getKeyPoint( 31 ).xf, initialXf, DataModel::ToothStages::COMBINED_XF_EPSILON ) );
}

TEST( SmileInspectorTests_CollapseWaits, AKeyPointOfAnotherOriginIsNotTouched )
{
    auto stages = planOfLength( cFinalStage );
    const MR::AffineXf3f initialXf = stages.getInitialXf();
    stages.setKeyPoint( 13, keyPointOf( initialXf, DataModel::StagingKeyPointOrigin::Doctor ) );
    stages.setKeyPoint( 29, keyPointOf( initialXf, DataModel::StagingKeyPointOrigin::Planner ) );
    stages.setKeyPoint( 31, keyPointOf( initialXf, DataModel::StagingKeyPointOrigin::Planner ) );

    StagingPlanState::collapseWaits( stages, DataModel::StagingKeyPointOrigin::Planner );

    // the doctor's point at 13 stays even though it repeats the pose; only the planner's 29 sat inside the run
    EXPECT_EQ( stagesWithKeyPoints( stages ), ( std::vector<int>{ 0, 13, 31, cFinalStage } ) );
}

TEST( SmileInspectorTests_CollapseWaits, MovementBetweenTwoWaitsKeepsEveryKeyPoint )
{
    auto stages = planOfLength( cFinalStage );
    const auto planner = DataModel::StagingKeyPointOrigin::Planner;
    stages.setKeyPoint( 15, keyPointOf( stages.getInitialXf(), planner ) );
    stages.setKeyPoint( 19, keyPointOf( shiftedBy( 1.f ), planner ) );
    stages.setKeyPoint( 20, keyPointOf( shiftedBy( 2.f ), planner ) );
    stages.setKeyPoint( 34, keyPointOf( shiftedBy( 2.f ), planner ) );
    stages.setKeyPoint( 41, keyPointOf( shiftedBy( 4.f ), planner ) );

    StagingPlanState::collapseWaits( stages, planner );

    // 0-15 and 20-34 are waits of two key points each: nothing sits inside them, so nothing is dropped
    EXPECT_EQ( stagesWithKeyPoints( stages ), ( std::vector<int>{ 0, 15, 19, 20, 34, 41, cFinalStage } ) );
}
