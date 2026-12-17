#include "DentalGeometry/AutoIPR.h"

#include "DataModel/JawPair.h"
#include "DataModel/TeethIPRUtils.h"
#include "DataModel/ToothId.h"

#include <gtest/gtest.h>

#include <optional>
#include <vector>

namespace
{

const DataModel::ToothPairId cCanineLateral{ ToothID::fromFdi( 13 ), ToothID::fromFdi( 12 ) };
const DataModel::ToothPairId cLateralCentral{ ToothID::fromFdi( 12 ), ToothID::fromFdi( 11 ) };
const DataModel::ToothPairId cCentralCentral{ ToothID::fromFdi( 11 ), ToothID::fromFdi( 21 ) };

constexpr float cStep = 0.1f;

AutoIPR::Limits makeLimits()
{
    return {
        .minIprPerContact = 0.1f,
        .maxIprPerContact = 0.5f,
        .maxIprPerJaw = 3.f,
        .maxUncompensatedOverlap = -0.004999f };
}

std::optional<float> addedTo( const AutoIPR::Proposal& proposal, const DataModel::ToothPairId& toothPair )
{
    for ( const AutoIPR::AddedIPR& addition : proposal.additions )
    {
        if ( addition.toothPair == toothPair )
            return addition.value;
    }
    return std::nullopt;
}

} // namespace

TEST( SmileInspectorTests_AutoIPR, LeavesContactsWithinTheToleranceAlone )
{
    const std::vector<AutoIPR::MeasuredContact> contacts{
        { cCanineLateral, 0.12f, 0.f },
        { cLateralCentral, 0.f, 0.f },
        { cCentralCentral, -0.004f, 0.f },
    };

    const auto proposal = AutoIPR::propose( contacts, 0.f, makeLimits(), cStep );

    EXPECT_TRUE( proposal.additions.empty() );
    EXPECT_EQ( proposal.shortContacts.size(), 0u );
}

TEST( SmileInspectorTests_AutoIPR, RoundsTheNeedUpToTheStepLeavingNoMoreThanTheTolerance )
{
    const std::vector<AutoIPR::MeasuredContact> contacts{
        { cCanineLateral, -0.104f, 0.f },
        { cLateralCentral, -0.106f, 0.f },
        { cCentralCentral, -0.03f, 0.f },
    };

    const auto proposal = AutoIPR::propose( contacts, 0.f, makeLimits(), cStep );

    ASSERT_EQ( proposal.additions.size(), 3u );
    EXPECT_FLOAT_EQ( *addedTo( proposal, cCanineLateral ), 0.1f );
    EXPECT_FLOAT_EQ( *addedTo( proposal, cLateralCentral ), 0.2f );
    EXPECT_FLOAT_EQ( *addedTo( proposal, cCentralCentral ), 0.1f );
    EXPECT_NEAR( proposal.addedTotal, 0.4f, 1e-5f );
    EXPECT_EQ( proposal.shortContacts.size(), 0u );
}

TEST( SmileInspectorTests_AutoIPR, GivesAtLeastTheMinimumPerContact )
{
    auto limits = makeLimits();
    limits.minIprPerContact = 0.3f;
    const std::vector<AutoIPR::MeasuredContact> contacts{ { cCanineLateral, -0.05f, 0.f } };

    const auto proposal = AutoIPR::propose( contacts, 0.f, limits, cStep );

    ASSERT_EQ( proposal.additions.size(), 1u );
    EXPECT_FLOAT_EQ( proposal.additions.front().value, 0.3f );
}

TEST( SmileInspectorTests_AutoIPR, CountsTheIPRAlreadyPlannedOnTheContactAgainstItsLimit )
{
    // the distance is measured with the planned 0.4 mm already stripped, so only the rest of the overlap is needed
    const std::vector<AutoIPR::MeasuredContact> contacts{ { cCanineLateral, -0.25f, 0.4f } };

    const auto proposal = AutoIPR::propose( contacts, 0.4f, makeLimits(), cStep );

    ASSERT_EQ( proposal.additions.size(), 1u );
    EXPECT_FLOAT_EQ( proposal.additions.front().value, 0.1f );
    EXPECT_EQ( proposal.shortContacts.size(), 1u );
}

TEST( SmileInspectorTests_AutoIPR, AddsNothingToAContactAtItsLimit )
{
    const std::vector<AutoIPR::MeasuredContact> contacts{ { cCanineLateral, -0.2f, 0.5f } };

    const auto proposal = AutoIPR::propose( contacts, 0.5f, makeLimits(), cStep );

    EXPECT_TRUE( proposal.additions.empty() );
    ASSERT_EQ( proposal.shortContacts.size(), 1u );
    EXPECT_EQ( proposal.shortContacts.front().contact.toothPair, cCanineLateral );
    EXPECT_FLOAT_EQ( proposal.shortContacts.front().needed, 0.2f );
    EXPECT_FLOAT_EQ( proposal.shortContacts.front().added, 0.f );
    EXPECT_EQ( proposal.shortContacts.front().reason, AutoIPR::ShortReason::ContactLimit );
}

TEST( SmileInspectorTests_AutoIPR, ServesTheDeepestOverlapsFirstWhenTheJawLimitRunsOut )
{
    auto limits = makeLimits();
    limits.maxIprPerJaw = 1.f;
    const std::vector<AutoIPR::MeasuredContact> contacts{
        { cCanineLateral, -0.15f, 0.f },
        { cLateralCentral, -0.38f, 0.f },
        { cCentralCentral, -0.28f, 0.f },
    };

    const auto proposal = AutoIPR::propose( contacts, 0.2f, limits, cStep );

    EXPECT_FLOAT_EQ( *addedTo( proposal, cLateralCentral ), 0.4f );
    EXPECT_FLOAT_EQ( *addedTo( proposal, cCentralCentral ), 0.3f );
    EXPECT_FLOAT_EQ( *addedTo( proposal, cCanineLateral ), 0.1f );
    EXPECT_NEAR( proposal.addedTotal, 0.8f, 1e-5f );
    ASSERT_EQ( proposal.shortContacts.size(), 1u );
    EXPECT_EQ( proposal.shortContacts.front().reason, AutoIPR::ShortReason::JawLimit );
}

TEST( SmileInspectorTests_AutoIPR, SkipsAContactTheJawCanNoLongerGiveItsMinimum )
{
    auto limits = makeLimits();
    limits.minIprPerContact = 0.2f;
    limits.maxIprPerJaw = 0.5f;
    const std::vector<AutoIPR::MeasuredContact> contacts{
        { cCanineLateral, -0.38f, 0.f },
        { cLateralCentral, -0.05f, 0.f },
    };

    const auto proposal = AutoIPR::propose( contacts, 0.f, limits, cStep );

    ASSERT_EQ( proposal.additions.size(), 1u );
    EXPECT_EQ( proposal.additions.front().toothPair, cCanineLateral );
    ASSERT_EQ( proposal.shortContacts.size(), 1u );
    EXPECT_EQ( proposal.shortContacts.front().reason, AutoIPR::ShortReason::MinimumAboveRoom );
    EXPECT_FLOAT_EQ( proposal.shortContacts.front().roomLeft, 0.1f );
}

TEST( SmileInspectorTests_AutoIPR, JawOverlapTotalGivesOneStepForTheShallowOverlapsTheRedistributionLeft )
{
    auto limits = makeLimits();
    limits.maxUncompensatedOverlap = -0.05f;
    // contacts the redistribution left 0.005 mm too deep: 0.015 mm in all, one step covers it once shared out
    std::vector<AutoIPR::MeasuredContact> contacts;
    for ( const auto& toothPair : { cCanineLateral, cLateralCentral, cCentralCentral } )
        contacts.push_back( { toothPair, -0.055f, 0.f } );

    const auto proposal = AutoIPR::propose( contacts, 0.f, limits, cStep, AutoIPR::Allocation::JawOverlapTotal );

    ASSERT_EQ( proposal.additions.size(), 1u );
    EXPECT_FLOAT_EQ( proposal.addedTotal, 0.1f );
}

TEST( SmileInspectorTests_AutoIPR, JawOverlapTotalSharesTheRoundedSumAStepAtATimeDeepestFirst )
{
    const std::vector<AutoIPR::MeasuredContact> contacts{
        { cCanineLateral, -0.25f, 0.f },
        { cLateralCentral, -0.3f, 0.f },
    };

    const auto proposal = AutoIPR::propose( contacts, 0.f, makeLimits(), cStep, AutoIPR::Allocation::JawOverlapTotal );

    EXPECT_NEAR( *addedTo( proposal, cLateralCentral ), 0.3f, 1e-5f );
    EXPECT_NEAR( *addedTo( proposal, cCanineLateral ), 0.3f, 1e-5f );
    EXPECT_NEAR( proposal.addedTotal, 0.6f, 1e-5f );
}

TEST( SmileInspectorTests_AutoIPR, LeavesOutAPairWithBothTeethOutsideTheRegion )
{
    DentalBitset anteriorRegion;
    anteriorRegion.insert( ToothID::fromFdi( 11 ) );
    anteriorRegion.insert( ToothID::fromFdi( 12 ) );

    EXPECT_TRUE( AutoIPR::pairInRegion( cLateralCentral, anteriorRegion ) );
    EXPECT_TRUE( AutoIPR::pairInRegion( cCanineLateral, anteriorRegion ) );
    EXPECT_FALSE( AutoIPR::pairInRegion( { ToothID::fromFdi( 16 ), ToothID::fromFdi( 15 ) }, anteriorRegion ) );
    EXPECT_TRUE( AutoIPR::pairInRegion( { ToothID::fromFdi( 16 ), ToothID::fromFdi( 15 ) }, std::nullopt ) );
}

TEST( SmileInspectorTests_AutoIPR, AppliesOnTheFirstStageOnTopOfWhatItCarries )
{
    DataModel::JawPair jawPair;
    TeethIPRUtils::setTeethIPR( 0.2f, jawPair, cCanineLateral, 0 );
    TeethIPRUtils::setTeethIPR( 0.1f, jawPair, cCentralCentral, 5 );

    AutoIPR::Proposal proposal;
    proposal.additions = { { cCanineLateral, 0.1f }, { cLateralCentral, 0.3f } };
    AutoIPR::apply( jawPair, proposal );

    EXPECT_NEAR( TeethIPRUtils::getIPRForStage( jawPair, cCanineLateral, 0 )->iprValue, 0.3f, 1e-5f );
    EXPECT_NEAR( TeethIPRUtils::getIPRForStage( jawPair, cLateralCentral, 0 )->iprValue, 0.3f, 1e-5f );
    EXPECT_NEAR( AutoIPR::plannedIPROnJaw( jawPair, JawType::Upper ), 0.7f, 1e-5f );
    EXPECT_FLOAT_EQ( AutoIPR::plannedIPROnJaw( jawPair, JawType::Lower ), 0.f );
}
