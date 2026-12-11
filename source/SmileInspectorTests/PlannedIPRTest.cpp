#include "DentalGeometry/TeethContacts.h"

#include "DataModel/JawPair.h"
#include "DataModel/TeethIPRUtils.h"
#include "DataModel/ToothId.h"
#include "DataModel/ToothPairId.h"

#include <gtest/gtest.h>

#include <memory>

// How much enamel a pair of neighbours has had stripped by a given moment of the treatment. It is what separates a
// measured interproximal distance from the one the teeth will really have, and TeethContacts::ContactMeasurer is
// built on it: nothing for the meshes as they are, the stages behind a stage, or the whole plan at its end.

namespace
{

const ToothID cCanine = ToothID::fromFdi( 13 );
const ToothID cLateralIncisor = ToothID::fromFdi( 12 );
const ToothID cCentralIncisor = ToothID::fromFdi( 11 );

const DataModel::ToothPairId cStrippedPair{ cCanine, cLateralIncisor };

// three separate IPRs on one contact, spread over the plan, on the 0.1 mm grid real strips come in
std::shared_ptr<DataModel::JawPair> jawPairWithIPR()
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    TeethIPRUtils::setTeethIPR( 0.2f, *jawPair, cStrippedPair, 3 );
    TeethIPRUtils::setTeethIPR( 0.3f, *jawPair, cStrippedPair, 7 );
    TeethIPRUtils::setTeethIPR( 0.2f, *jawPair, cStrippedPair, 11 );
    return jawPair;
}

} // namespace

TEST( PlannedIPRBetween, AStageCountsTheStagesBehindItAndItself )
{
    const auto jawPair = jawPairWithIPR();

    EXPECT_FLOAT_EQ( TeethContacts::plannedIPRBetween( *jawPair, cCanine, cLateralIncisor, 0 ), 0.f );
    EXPECT_FLOAT_EQ( TeethContacts::plannedIPRBetween( *jawPair, cCanine, cLateralIncisor, 3 ), 0.2f );
    EXPECT_FLOAT_EQ( TeethContacts::plannedIPRBetween( *jawPair, cCanine, cLateralIncisor, 6 ), 0.2f );
    EXPECT_FLOAT_EQ( TeethContacts::plannedIPRBetween( *jawPair, cCanine, cLateralIncisor, 7 ), 0.5f );
    EXPECT_FLOAT_EQ( TeethContacts::plannedIPRBetween( *jawPair, cCanine, cLateralIncisor, 11 ), 0.7f );
}

TEST( PlannedIPRBetween, NoStageCountsTheWholePlan )
{
    const auto jawPair = jawPairWithIPR();

    EXPECT_FLOAT_EQ( TeethContacts::plannedIPRBetween( *jawPair, cCanine, cLateralIncisor ), 0.7f );
}

// a tool measuring a pair backwards along the arch asks for the same contact, so it must get the same answer
TEST( PlannedIPRBetween, ThePairIsFoundInEitherOrder )
{
    const auto jawPair = jawPairWithIPR();

    EXPECT_FLOAT_EQ( TeethContacts::plannedIPRBetween( *jawPair, cLateralIncisor, cCanine ), 0.7f );
    EXPECT_FLOAT_EQ( TeethContacts::plannedIPRBetween( *jawPair, cLateralIncisor, cCanine, 3 ), 0.2f );
}

TEST( PlannedIPRBetween, APairWithoutIPRHasNothingStripped )
{
    const auto jawPair = jawPairWithIPR();

    EXPECT_FLOAT_EQ( TeethContacts::plannedIPRBetween( *jawPair, cLateralIncisor, cCentralIncisor ), 0.f );
    EXPECT_FLOAT_EQ( TeethContacts::plannedIPRBetween( *jawPair, cLateralIncisor, cCentralIncisor, 11 ), 0.f );
}
