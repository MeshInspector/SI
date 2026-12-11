#include "DentalGeometry/IPContactsRedistribution.h"
#include "DentalGeometry/RedesignArchForm.h"

#include "DataModel/DentalBitset.h"
#include "DataModel/DentalContainer.h"
#include "DataModel/JawType.h"
#include "DataModel/ToothId.h"

#include <gtest/gtest.h>

#include <memory>
#include <vector>

namespace
{

DentalBitset fdiSet( const std::vector<int>& fdis )
{
    return DentalBitset::fromFdiVector( fdis );
}

const DentalBitset cFullUpperRow = DentalBitset::Presets::upperTeeth();
const DentalBitset cRowFrom16To28 = cFullUpperRow - fdiSet( { 18, 17 } );
const DentalBitset cBothEndsOfTheRow = fdiSet( { 18, 17, 16, 15, 25, 26, 27, 28 } );
const DentalBitset cAroundTheMidline = fdiSet( { 13, 12, 11, 21, 22, 23 } );

// splitTeethContainer never looks into a tooth, only at the ids, so empty pointers are enough
DentalContainer<std::shared_ptr<DataModel::Tooth>> fullUpperRowTeeth()
{
    DentalContainer<std::shared_ptr<DataModel::Tooth>> teeth;
    teeth.fill( cFullUpperRow, {} );
    return teeth;
}

// a DentalContainer grows on write only, so the contacts every tooth is looked up in must exist, even if empty
DentalContainer<std::shared_ptr<DataModel::TeethContact>> noContacts()
{
    DentalContainer<std::shared_ptr<DataModel::TeethContact>> contacts;
    contacts.fill( cFullUpperRow, {} );
    return contacts;
}

// redistributeTeeth leaves the first and the last tooth of an interval where they are, and skips intervals under three
DentalBitset teethRedistributeMoves( const DentalBitset& movable )
{
    DentalBitset moved;
    for ( const auto& interval :
          IPContactsRedistribution::splitTeethContainer( fullUpperRowTeeth(), movable, noContacts() ) )
    {
        if ( interval.count() < 3 )
            continue;

        DentalBitset inner = interval.index();
        inner.remove( inner.firstId() );
        inner.remove( inner.lastId() );
        moved = moved | inner;
    }
    return moved;
}

struct ArchDesignInterval
{
    DentalBitset moved;
    ToothID fixedFront;
    ToothID fixedBack;
};

ArchDesignInterval archDesignIntervalAround( const DentalBitset& movable, int contactFrontFdi, int contactBackFdi )
{
    ArchDesignInterval interval;
    interval.moved = RedesignArch::getMovableTeeth(
        ToothID::fromFdi( contactFrontFdi ), ToothID::fromFdi( contactBackFdi ), movable, cFullUpperRow,
        interval.fixedFront, interval.fixedBack );
    return interval;
}

// the teeth the midline lock takes out of Redistribute before the intervals are cut
DentalBitset withoutCentralIncisors( const DentalBitset& region )
{
    return region - fdiSet( { 11, 21 } );
}

} // namespace

TEST( SmileInspectorTests_RegionMovableTeeth, RedistributeMovesTheSingleToothOfTheRegion )
{
    EXPECT_EQ( teethRedistributeMoves( fdiSet( { 16 } ) ), fdiSet( { 16 } ) );
}

TEST( SmileInspectorTests_RegionMovableTeeth, ArchDesignMovesTheSingleToothBetweenItsNeighbours )
{
    const auto interval = archDesignIntervalAround( fdiSet( { 16 } ), 17, 16 );
    EXPECT_EQ( interval.moved, fdiSet( { 16 } ) );
    EXPECT_EQ( interval.fixedFront, ToothID::fromFdi( 17 ) );
    EXPECT_EQ( interval.fixedBack, ToothID::fromFdi( 15 ) );
}

TEST( SmileInspectorTests_RegionMovableTeeth, RedistributeKeepsTheLastToothOfTheRowInPlace )
{
    EXPECT_EQ( teethRedistributeMoves( cRowFrom16To28 ), cRowFrom16To28 - fdiSet( { 28 } ) );
}

TEST( SmileInspectorTests_RegionMovableTeeth, LockedMidlineTakesTheCentralIncisorsOutOfRedistribute )
{
    EXPECT_EQ(
        teethRedistributeMoves( withoutCentralIncisors( cRowFrom16To28 ) ),
        withoutCentralIncisors( cRowFrom16To28 ) - fdiSet( { 28 } ) );
}

TEST( SmileInspectorTests_RegionMovableTeeth, ArchDesignMovesTheLastToothOfTheRow )
{
    const auto interval = archDesignIntervalAround( cRowFrom16To28, 13, 12 );
    EXPECT_EQ( interval.moved, cRowFrom16To28 );
    EXPECT_EQ( interval.fixedFront, ToothID::fromFdi( 17 ) );
    EXPECT_FALSE( interval.fixedBack.isValid() );
}

TEST( SmileInspectorTests_RegionMovableTeeth, RedistributeKeepsBothEndsOfTheRowInPlace )
{
    EXPECT_EQ( teethRedistributeMoves( cBothEndsOfTheRow ), cBothEndsOfTheRow - fdiSet( { 18, 28 } ) );
}

TEST( SmileInspectorTests_RegionMovableTeeth, ArchDesignMovesBothEndsOfTheRow )
{
    const auto rightPart = archDesignIntervalAround( cBothEndsOfTheRow, 17, 16 );
    EXPECT_EQ( rightPart.moved, fdiSet( { 18, 17, 16, 15 } ) );
    EXPECT_FALSE( rightPart.fixedFront.isValid() );
    EXPECT_EQ( rightPart.fixedBack, ToothID::fromFdi( 14 ) );

    const auto leftPart = archDesignIntervalAround( cBothEndsOfTheRow, 26, 27 );
    EXPECT_EQ( leftPart.moved, fdiSet( { 25, 26, 27, 28 } ) );
    EXPECT_EQ( leftPart.fixedFront, ToothID::fromFdi( 24 ) );
    EXPECT_FALSE( leftPart.fixedBack.isValid() );
}

TEST( SmileInspectorTests_RegionMovableTeeth, RedistributeMovesTheWholeRegionBoundedOnBothSides )
{
    EXPECT_EQ( teethRedistributeMoves( cAroundTheMidline ), cAroundTheMidline );
    EXPECT_EQ(
        teethRedistributeMoves( withoutCentralIncisors( cAroundTheMidline ) ),
        withoutCentralIncisors( cAroundTheMidline ) );
}

TEST( SmileInspectorTests_RegionMovableTeeth, ArchDesignTakesBoundsFromBothSidesOfTheMidline )
{
    const auto interval = archDesignIntervalAround( cAroundTheMidline, 11, 21 );
    EXPECT_EQ( interval.moved, cAroundTheMidline );
    EXPECT_EQ( interval.fixedFront, ToothID::fromFdi( 14 ) );
    EXPECT_EQ( interval.fixedBack, ToothID::fromFdi( 24 ) );
    EXPECT_NE( interval.fixedFront.quadrant(), interval.fixedBack.quadrant() );
}

TEST( SmileInspectorTests_RegionMovableTeeth, ArchDesignPinsTheEndsWhenTheWholeRowMoves )
{
    const auto interval = archDesignIntervalAround( cFullUpperRow, 11, 21 );
    EXPECT_EQ( interval.moved, cFullUpperRow - fdiSet( { 18, 28 } ) );
    EXPECT_EQ( interval.fixedFront, ToothID::fromFdi( 18 ) );
    EXPECT_EQ( interval.fixedBack, ToothID::fromFdi( 28 ) );
}
