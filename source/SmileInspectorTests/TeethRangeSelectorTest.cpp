#include "SmileInspectorPlugins/TeethRangeSelector.h"

#include "DataModel/DentalBitset.h"
#include "DataModel/JawQuadrant.h"
#include "DataModel/JawType.h"
#include "DataModel/ToothId.h"

#include <gtest/gtest.h>

namespace
{

using SI::UI::TeethRangeSelector;
using SI::UI::TeethSelectionMode;

DentalBitset teeth( const std::vector<int>& fdis )
{
    return DentalBitset::fromFdiVector( fdis );
}

void click( TeethRangeSelector& selector, int fdi, bool addRegion = false )
{
    selector.clickTooth( ToothID::fromFdi( fdi ), addRegion );
}

} // namespace

TEST( SmileInspectorTests_TeethRangeSelector, DefaultsToFourPerQuadrant )
{
    const TeethRangeSelector selector;
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 14, 13, 12, 11, 21, 22, 23, 24 } ) );
    EXPECT_EQ( selector.range( JawType::Lower ), teeth( { 44, 43, 42, 41, 31, 32, 33, 34 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, SymmetricPresetsCoverBothJaws )
{
    TeethRangeSelector selector;

    selector.setSymmetricRange( 3 );
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 13, 12, 11, 21, 22, 23 } ) );
    EXPECT_EQ( selector.range( JawType::Lower ), teeth( { 43, 42, 41, 31, 32, 33 } ) );

    selector.setSymmetricRange( 5 );
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 15, 14, 13, 12, 11, 21, 22, 23, 24, 25 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, PresetIsClampedToTheQuadrant )
{
    TeethRangeSelector selector;

    selector.setSymmetricRange( 0 );
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 11, 21 } ) );

    selector.setSymmetricRange( 20 );
    EXPECT_EQ( selector.range( JawType::Upper ), DentalBitset::Presets::upperTeeth() );
}

TEST( SmileInspectorTests_TeethRangeSelector, UnknownJawHasNoRange )
{
    const TeethRangeSelector selector;
    EXPECT_TRUE( selector.range( JawType::Unknown ).empty() );
}

TEST( SmileInspectorTests_TeethRangeSelector, PonticClicksAreIgnored )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 15 );
    selector.clickTooth( ToothID::fromToothIndexAndBitIndex( ToothID::fromFdi( 23 ).toothIndex(), 1 ) );
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 15 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, SymmetricModeMovesTheBoundOfTheClickedHalfOnly )
{
    TeethRangeSelector selector( TeethSelectionMode::SymmetricFromMidline );

    click( selector, 17 );
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 17, 16, 15, 14, 13, 12, 11, 21, 22, 23, 24 } ) );

    click( selector, 22 );
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 17, 16, 15, 14, 13, 12, 11, 21, 22 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, SymmetricModeKeepsTheJawsApart )
{
    TeethRangeSelector selector( TeethSelectionMode::SymmetricFromMidline );

    click( selector, 36 );
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 14, 13, 12, 11, 21, 22, 23, 24 } ) );
    EXPECT_EQ( selector.range( JawType::Lower ), teeth( { 44, 43, 42, 41, 31, 32, 33, 34, 35, 36 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, SymmetricModeNeverLeavesTheMidline )
{
    TeethRangeSelector selector( TeethSelectionMode::SymmetricFromMidline );

    click( selector, 48 );
    click( selector, 42 );
    const auto range = selector.range( JawType::Lower );
    EXPECT_TRUE( range[ToothID::fromFdi( 41 )] );
    EXPECT_TRUE( range[ToothID::fromFdi( 31 )] );
}

TEST( SmileInspectorTests_TeethRangeSelector, APlainClickStartsTheSelectionOver )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 42 );
    EXPECT_EQ( selector.range( JawType::Lower ), teeth( { 42 } ) );

    click( selector, 48 );
    EXPECT_EQ( selector.range( JawType::Lower ), teeth( { 42, 43, 44, 45, 46, 47, 48 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, SpanModeSelectsOneHalfArchInEitherClickOrder )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 48 );
    click( selector, 42 );
    EXPECT_EQ( selector.range( JawType::Lower ), teeth( { 42, 43, 44, 45, 46, 47, 48 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, SpanModeCrossesTheMidline )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 13 );
    click( selector, 23 );
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 13, 12, 11, 21, 22, 23 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, SpanModeTakesASingleTooth )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 26 );
    click( selector, 26 );
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 26 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, APlainPairReplacesEverythingSelectedBefore )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 13 );
    click( selector, 23 );
    click( selector, 25 );
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 25 } ) );

    click( selector, 27 );
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 25, 26, 27 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, EachJawKeepsItsOwnPendingClick )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 15 );
    click( selector, 45 );
    click( selector, 48 );
    EXPECT_EQ( selector.range( JawType::Lower ), teeth( { 45, 46, 47, 48 } ) );

    click( selector, 13 );
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 15, 14, 13 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, CtrlAddsARegionAndLeavesTheOnesBefore )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 13 );
    click( selector, 11 );
    click( selector, 25, true );
    click( selector, 27 );

    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 13, 12, 11, 25, 26, 27 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, CtrlAddsAsManyRegionsAsAsked )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 17 );
    click( selector, 16 );
    click( selector, 13, true );
    click( selector, 12 );
    click( selector, 22, true );
    click( selector, 23 );
    click( selector, 27, true );
    click( selector, 28 );

    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 17, 16, 13, 12, 22, 23, 27, 28 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, RegionsWithAGapStayApart )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 17 );
    click( selector, 16 );
    click( selector, 13, true );
    click( selector, 12 );

    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 17, 16, 13, 12 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, OverlappingRegionsBecomeOne )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 15 );
    click( selector, 12 );
    click( selector, 13, true );
    click( selector, 21 );

    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 15, 14, 13, 12, 11, 21 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, NeighbouringRegionsBecomeOne )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 15 );
    click( selector, 13 );
    click( selector, 12, true );
    click( selector, 11 );

    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 15, 14, 13, 12, 11 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, APresetReplacesWhateverWasSelected )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 17 );
    click( selector, 16 );
    click( selector, 13, true );
    click( selector, 12 );

    selector.setSymmetricRange( 3 );
    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 13, 12, 11, 21, 22, 23 } ) );
}

TEST( SmileInspectorTests_TeethRangeSelector, APresetDropsAPendingClick )
{
    TeethRangeSelector selector( TeethSelectionMode::Span );

    click( selector, 17 );
    selector.setSymmetricRange( 3 );
    click( selector, 25 );

    EXPECT_EQ( selector.range( JawType::Upper ), teeth( { 25 } ) );
}
