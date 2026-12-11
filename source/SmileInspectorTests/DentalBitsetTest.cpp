#include "DataModel/DentalBitset.h"
#include "DataModel/JawQuadrant.h"
#include "DataModel/JawType.h"
#include "DataModel/ToothId.h"

#include "Utils/JsonReflections.h"

#include <gtest/gtest.h>
#include <json/value.h>
#include <tbb/parallel_for_each.h>

#include <algorithm>
#include <iostream>
#include <iterator>
#include <set>
#include <vector>

namespace
{

// A copy of the private layout of DentalBitset.cpp: the Ranges test states the order it expects through it.
inline bool needFlipLayerOrder( const int toothIndex )
{
    return ( toothIndex >> 3 ) & 1;
}

inline int toVerticalIndex( const int index, const int verticalSize )
{
    const int toothIndex = index & 31;
    const int bitIndex = index >> 5;
    const int offset = needFlipLayerOrder( toothIndex ) ? ( verticalSize - 1 - bitIndex ) : bitIndex;
    return offset + toothIndex * verticalSize;
}

} // namespace

TEST( SmileInspectorTests_DentalBitset, BasicUse )
{
    DentalBitset bitset;
    ASSERT_EQ( bitset.count(), 0 );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 11 )] );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 111 )] );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 1111 )] );
    bitset.insert( ToothID::fromFdi( 11 ) );
    bitset.insert( ToothID::fromFdi( 21 ) );
    bitset.insert( ToothID::fromFdi( 31 ) );
    bitset.insert( ToothID::fromFdi( 41 ) );
    ASSERT_EQ( bitset.count(), 4 );
    for ( int i = 1; i <= 4; ++i )
    {
        ASSERT_TRUE( bitset[ToothID::fromFdi( i * 10 + 1 )] );
        for ( int j = 2; j <= 8; ++j )
        {
            ASSERT_FALSE( bitset[ToothID::fromFdi( i * 10 + j )] );
        }
    }
    ASSERT_FALSE( bitset[ToothID::fromFdi( 111 )] );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 1111 )] );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 11111 )] );
    bitset.insert( ToothID::fromFdi( 111 ) );
    bitset.insert( ToothID::fromFdi( 1111 ) );
    bitset.insert( ToothID::fromFdi( 11111 ) );
    ASSERT_EQ( bitset.count(), 7 );
    ASSERT_TRUE( bitset[ToothID::fromFdi( 111 )] );
    ASSERT_TRUE( bitset[ToothID::fromFdi( 1111 )] );
    ASSERT_TRUE( bitset[ToothID::fromFdi( 11111 )] );
    bitset.set( ToothID::fromFdi( 111 ), false );
    bitset.set( ToothID::fromFdi( 1111 ), false );
    bitset.set( ToothID::fromFdi( 11111 ), false );
    ASSERT_EQ( bitset.count(), 4 );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 111 )] );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 1111 )] );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 11111 )] );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 222 )] );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 2222 )] );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 22222 )] );
    bitset.set( ToothID::fromFdi( 222 ), true );
    bitset.set( ToothID::fromFdi( 2222 ), true );
    bitset.set( ToothID::fromFdi( 22222 ), true );
    ASSERT_EQ( bitset.count(), 7 );
    ASSERT_TRUE( bitset[ToothID::fromFdi( 222 )] );
    ASSERT_TRUE( bitset[ToothID::fromFdi( 2222 )] );
    ASSERT_TRUE( bitset[ToothID::fromFdi( 22222 )] );
    bitset.remove( ToothID::fromFdi( 222 ) );
    bitset.remove( ToothID::fromFdi( 2222 ) );
    bitset.remove( ToothID::fromFdi( 22222 ) );
    ASSERT_EQ( bitset.count(), 4 );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 222 )] );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 2222 )] );
    ASSERT_FALSE( bitset[ToothID::fromFdi( 22222 )] );
    bitset.remove( ToothID::fromFdi( 11 ) );
    bitset.remove( ToothID::fromFdi( 21 ) );
    bitset.remove( ToothID::fromFdi( 31 ) );
    bitset.remove( ToothID::fromFdi( 41 ) );
    ASSERT_EQ( bitset.count(), 0 );
    ASSERT_TRUE( bitset.empty() );
}

TEST( SmileInspectorTests_DentalBitset, BitOperators )
{
    DentalBitset bitset1;
    bitset1.insert( ToothID::fromFdi( 11 ) );
    bitset1.insert( ToothID::fromFdi( 21 ) );
    bitset1.insert( ToothID::fromFdi( 31 ) );

    DentalBitset bitset2;
    bitset2.insert( ToothID::fromFdi( 21 ) );
    bitset2.insert( ToothID::fromFdi( 31 ) );
    bitset2.insert( ToothID::fromFdi( 41 ) );

    DentalBitset andResult = bitset1 & bitset2;
    ASSERT_EQ( andResult.count(), 2 );
    ASSERT_TRUE( andResult[ToothID::fromFdi( 21 )] );
    ASSERT_TRUE( andResult[ToothID::fromFdi( 31 )] );
    ASSERT_FALSE( andResult[ToothID::fromFdi( 11 )] );
    ASSERT_FALSE( andResult[ToothID::fromFdi( 41 )] );

    DentalBitset orResult = bitset1 | bitset2;
    ASSERT_EQ( orResult.count(), 4 );
    ASSERT_TRUE( orResult[ToothID::fromFdi( 11 )] );
    ASSERT_TRUE( orResult[ToothID::fromFdi( 21 )] );
    ASSERT_TRUE( orResult[ToothID::fromFdi( 31 )] );
    ASSERT_TRUE( orResult[ToothID::fromFdi( 41 )] );

    bitset2.insert( ToothID::fromFdi( 141 ) );
    bitset2.insert( ToothID::fromFdi( 241 ) );
    bitset2.insert( ToothID::fromFdi( 341 ) );

    ASSERT_EQ( ( bitset1 & bitset2 ).count(), 2 );
    ASSERT_EQ( ( bitset2 & bitset1 ).count(), 2 );
    ASSERT_EQ( ( bitset2 & DentalBitset() ).count(), 0 );
    ASSERT_TRUE( ( bitset2 & DentalBitset() ).empty() );

    ASSERT_EQ( bitset1, bitset1 );
    ASSERT_NE( bitset1, bitset2 );
    DentalBitset bitset3 = bitset1;
    ASSERT_EQ( bitset1, bitset3 );
    bitset3.insert( ToothID::fromFdi( 4445 ) );
    ASSERT_NE( bitset1, bitset3 );
    ASSERT_NE( bitset3, bitset1 );
    bitset3.remove( ToothID::fromFdi( 4445 ) );
    ASSERT_EQ( bitset1, bitset3 );
    ASSERT_EQ( bitset3, bitset1 );

    bitset3.clear();
    bitset3.insert( ToothID::fromFdi( 4445 ) );
    bitset3.insert( ToothID::fromFdi( 3445 ) );
    bitset3.insert( ToothID::fromFdi( 2445 ) );

    ASSERT_EQ( bitset1, bitset1 - bitset3 );
    ASSERT_EQ( bitset3, bitset3 - bitset1 );

    bitset3.clear();
    bitset3.insert( ToothID::fromFdi( 21 ) );
    ASSERT_TRUE( bitset1[ToothID::fromFdi( 21 )] );
    ASSERT_FALSE( ( bitset1 - bitset3 )[ToothID::fromFdi( 21 )] );
    auto bitset4 = ( bitset1 - bitset3 ) | bitset3;
    ASSERT_EQ( bitset1, bitset4 );
}

TEST( SmileInspectorTests_DentalBitset, IteratorsBound )
{
    const auto testEmpty = []( const DentalBitset::Range& range )
    {
        ASSERT_EQ( range.begin(), range.end() );

        ASSERT_EQ( DentalBitset::Iterator( range.begin() )++, range.begin() );
        ASSERT_NE( ++DentalBitset::Iterator( range.begin() ), range.begin() );
        ASSERT_EQ( DentalBitset::Iterator( range.end() )++, range.end() );
        ASSERT_NE( ++DentalBitset::Iterator( range.end() ), range.end() );

        ASSERT_EQ( DentalBitset::Iterator( range.begin() )--, range.begin() );
        ASSERT_NE( --DentalBitset::Iterator( range.begin() ), range.begin() );
        ASSERT_EQ( DentalBitset::Iterator( range.end() )--, range.end() );
        ASSERT_NE( --DentalBitset::Iterator( range.end() ), range.end() );

        ASSERT_EQ( DentalBitset::Iterator( range.begin() )++, range.end() );
        ASSERT_NE( ++DentalBitset::Iterator( range.begin() ), range.end() );
        ASSERT_EQ( DentalBitset::Iterator( range.begin() )--, range.end() );
        ASSERT_NE( --DentalBitset::Iterator( range.begin() ), range.end() );

        ASSERT_EQ( range.begin(), DentalBitset::Iterator( range.end() )++ );
        ASSERT_NE( range.begin(), ++DentalBitset::Iterator( range.end() ) );
        ASSERT_EQ( range.begin(), DentalBitset::Iterator( range.end() )-- );
        ASSERT_NE( range.begin(), --DentalBitset::Iterator( range.end() ) );
    };

    const auto testNotEmpty = []( const DentalBitset::Range& range )
    {
        ASSERT_NE( range.begin(), range.end() );

        ASSERT_EQ( DentalBitset::Iterator( range.begin() )++, range.begin() );
        ASSERT_NE( ++DentalBitset::Iterator( range.begin() ), range.begin() );
        ASSERT_EQ( DentalBitset::Iterator( range.end() )++, range.end() );
        ASSERT_NE( ++DentalBitset::Iterator( range.end() ), range.end() );

        ASSERT_EQ( DentalBitset::Iterator( range.begin() )--, range.begin() );
        ASSERT_NE( --DentalBitset::Iterator( range.begin() ), range.begin() );
        ASSERT_EQ( DentalBitset::Iterator( range.end() )--, range.end() );
        ASSERT_NE( --DentalBitset::Iterator( range.end() ), range.end() );

        ASSERT_NE( DentalBitset::Iterator( range.begin() )++, range.end() );
        ASSERT_EQ( ++DentalBitset::Iterator( range.begin() ), range.end() );
        ASSERT_NE( DentalBitset::Iterator( range.begin() )--, range.end() );
        ASSERT_NE( --DentalBitset::Iterator( range.begin() ), range.end() );

        ASSERT_NE( range.begin(), DentalBitset::Iterator( range.end() )++ );
        ASSERT_NE( range.begin(), ++DentalBitset::Iterator( range.end() ) );
        ASSERT_NE( range.begin(), DentalBitset::Iterator( range.end() )-- );
        ASSERT_EQ( range.begin(), --DentalBitset::Iterator( range.end() ) );
    };

    DentalBitset bitset;

    {
        auto it = bitset.begin();
        ASSERT_NE( ++it, bitset.end() );
        ASSERT_FALSE( it );
        ASSERT_EQ( --it, bitset.end() );
        ASSERT_FALSE( it );
        ASSERT_NE( --it, bitset.end() );
        ASSERT_FALSE( it );
    }

    testEmpty( bitset.range() );
    testEmpty( bitset.rangeReversed() );
    bitset.insert( ToothID::fromIndex( 20 ) );
    testNotEmpty( bitset.range() );
    testNotEmpty( bitset.rangeReversed() );

    testEmpty( bitset.rangeForBit( 1 ) );
    testEmpty( bitset.rangeForBitReversed( 1 ) );
    bitset.insert( ToothID::fromIndex( 40 ) );
    testNotEmpty( bitset.rangeForBit( 1 ) );
    testNotEmpty( bitset.rangeForBitReversed( 1 ) );
}

TEST( SmileInspectorTests_DentalBitset, Iterators )
{
    // tooth 21 is in quadrant 2 (UL), so its layers are ordered mesially (descending bitIndex): 321, 221, 121, 21
    std::vector<int> fdis = { 11, 111, 211, 321, 221, 121, 21, 31, 331, 731, 10031, 41 };
    DentalBitset bitset;
    ASSERT_FALSE( bitset.begin() );
    ASSERT_FALSE( bitset.end() );
    for ( auto fdi : fdis )
    {
        bitset.insert( ToothID::fromFdi( fdi ) );
    }
    {
        ASSERT_NE( ++bitset.begin(), bitset.begin() );
        auto it = bitset.begin();
        ASSERT_NE( it, bitset.end() );
        ASSERT_EQ( it++, bitset.begin() );

        while ( it )
        {
            ASSERT_NE( it++, bitset.end() );
        }
        ASSERT_EQ( it, bitset.end() );
    }
    auto it = fdis.begin();
    for ( auto id : bitset )
    {
        ASSERT_EQ( id.fdi(), *( it++ ) );
    }
    auto rit = fdis.rbegin();
    for ( auto id : bitset.rangeReversed() )
    {
        ASSERT_EQ( id.fdi(), *( rit++ ) );
    }
}

TEST( SmileInspectorTests_DentalBitset, Ranges )
{
    std::vector<int> fdis0 = { 11, 21, 31, 41 };
    std::vector<int> fdis1 = { 111, 121, 122, 123, 141, 145, 148 };
    std::vector<int> fdis2 = { 218, 212, 211, 221, 222, 231, 241 };
    std::vector<int> fdis100 = { 10011, 10021, 10031, 10041 };

    std::vector<int> fdisDirect;
    std::copy( fdis0.begin(), fdis0.end(), std::back_inserter( fdisDirect ) );
    std::copy( fdis1.begin(), fdis1.end(), std::back_inserter( fdisDirect ) );
    std::copy( fdis2.begin(), fdis2.end(), std::back_inserter( fdisDirect ) );
    std::copy( fdis100.begin(), fdis100.end(), std::back_inserter( fdisDirect ) );

    DentalBitset bitset;
    for ( auto fdi : fdisDirect )
    {
        bitset.insert( ToothID::fromFdi( fdi ) );
    }

    std::vector<int> fdisVertical = fdisDirect;
    std::sort(
        fdisVertical.begin(), fdisVertical.end(),
        [&bitset]( const int a, const int b )
        {
            return toVerticalIndex( ToothID::fromFdi( a ).index(), bitset.bitSize() ) <
                toVerticalIndex( ToothID::fromFdi( b ).index(), bitset.bitSize() );
        } );

    {
        auto it = fdis0.begin();
        for ( auto id : bitset.rangeForBit( 0 ) )
        {
            ASSERT_EQ( id.bitIndex(), 0 );
            ASSERT_EQ( id.fdi(), *( it++ ) );
        }
    }

    {
        auto it = fdis1.begin();
        for ( auto id : bitset.rangeForBit( 1 ) )
        {
            ASSERT_EQ( id.bitIndex(), 1 );
            ASSERT_EQ( id.fdi(), *( it++ ) );
        }
    }

    {
        auto it = fdis2.begin();
        for ( auto id : bitset.rangeForBit( 2 ) )
        {
            ASSERT_EQ( id.bitIndex(), 2 );
            ASSERT_EQ( id.fdi(), *( it++ ) );
        }
    }

    {
        auto it = fdis100.begin();
        for ( auto id : bitset.rangeForBit( 100 ) )
        {
            ASSERT_EQ( id.bitIndex(), 100 );
            ASSERT_EQ( id.fdi(), *( it++ ) );
        }
    }

    {
        auto it = fdisVertical.begin();
        for ( auto id : bitset )
        {
            ASSERT_EQ( id.fdi(), *( it++ ) );
        }
    }

    {
        auto it = fdisVertical.rbegin();
        for ( auto id : bitset.rangeReversed() )
        {
            ASSERT_EQ( id.fdi(), *( it++ ) );
        }
    }

    {
        auto it = fdisDirect.begin();
        for ( auto id : bitset.rangeBitOrdered() )
        {
            ASSERT_EQ( id.fdi(), *( it++ ) );
        }
    }

    {
        auto it = fdisDirect.rbegin();
        for ( auto id : bitset.rangeBitOrderedReversed() )
        {
            ASSERT_EQ( id.fdi(), *( it++ ) );
        }
    }

    {
        auto it = fdis0.rbegin();
        for ( auto id : bitset.rangeForBitReversed( 0 ) )
        {
            ASSERT_EQ( id.bitIndex(), 0 );
            ASSERT_EQ( id.fdi(), *( it++ ) );
        }
    }

    {
        auto it = fdis1.rbegin();
        for ( auto id : bitset.rangeForBitReversed( 1 ) )
        {
            ASSERT_EQ( id.bitIndex(), 1 );
            ASSERT_EQ( id.fdi(), *( it++ ) );
        }
    }

    {
        auto it = fdis2.rbegin();
        for ( auto id : bitset.rangeForBitReversed( 2 ) )
        {
            ASSERT_EQ( id.bitIndex(), 2 );
            ASSERT_EQ( id.fdi(), *( it++ ) );
        }
    }

    {
        auto it = fdis100.rbegin();
        for ( auto id : bitset.rangeForBitReversed( 100 ) )
        {
            ASSERT_EQ( id.bitIndex(), 100 );
            ASSERT_EQ( id.fdi(), *( it++ ) );
        }
    }
}

TEST( SmileInspectorTests_DentalBitset, Parallel )
{
    DentalBitset currentRange;
    for ( int i = 0; i < 1000; i += 5 )
    {
        currentRange.insert( ToothID::fromIndex( i ) );
    }
    std::vector<int> nextRange( 1000, 0 );
    tbb::parallel_for_each(
        std::begin( currentRange ), std::end( currentRange ),
        [&nextRange]( const ToothID id ) { nextRange[id.index()] = 1; } );
    for ( auto it = nextRange.begin(); it != nextRange.end(); ++it )
    {
        if ( *it == 1 )
        {
            ASSERT_TRUE(
                currentRange[ToothID::fromIndex( static_cast<int>( std::distance( nextRange.begin(), it ) ) )] );
        }
    }
}

TEST( SmileInspectorTests_DentalBitset, Predefined )
{
    {
        DentalBitset bitset = DentalBitset::fromVector( {} );
        ASSERT_TRUE( bitset.empty() );
        std::vector<ToothID> ids = {
            ToothID::fromFdi( 18 ), ToothID::fromFdi( 13 ), ToothID::fromFdi( 28 ), ToothID::fromFdi( 48 ) };
        for ( const auto id : ids )
        {
            bitset.insert( id );
        }
        ASSERT_EQ( bitset, DentalBitset::fromVector( ids ) );
    }

    {
        DentalBitset bitset = DentalBitset::fromFdiVector( {} );
        ASSERT_TRUE( bitset.empty() );
        std::vector<int> fdis = { 18, 13, 28, 48 };
        for ( const auto fdi : fdis )
        {
            bitset.insert( ToothID::fromFdi( fdi ) );
        }
        ASSERT_EQ( bitset, DentalBitset::fromFdiVector( fdis ) );
    }

    const auto compare = []( const DentalBitset& bitset, const std::vector<int>& fdis )
    {
        DentalBitset testBitset;
        for ( const auto fdi : fdis )
        {
            testBitset.insert( ToothID::fromFdi( fdi ) );
        }
        ASSERT_EQ( bitset, testBitset );
    };

    compare( DentalBitset::Presets::allTeeth(), { 18, 17, 16, 15, 14, 13, 12, 11, 21, 22, 23, 24, 25, 26, 27, 28,
                                                  38, 37, 36, 35, 34, 33, 32, 31, 41, 42, 43, 44, 45, 46, 47, 48 } );
    compare( DentalBitset::Presets::upperTeeth(), { 18, 17, 16, 15, 14, 13, 12, 11, 21, 22, 23, 24, 25, 26, 27, 28 } );
    compare( DentalBitset::Presets::lowerTeeth(), { 38, 37, 36, 35, 34, 33, 32, 31, 41, 42, 43, 44, 45, 46, 47, 48 } );
    compare( DentalBitset::Presets::leftTeeth(), { 21, 22, 23, 24, 25, 26, 27, 28, 38, 37, 36, 35, 34, 33, 32, 31 } );
    compare( DentalBitset::Presets::rightTeeth(), { 18, 17, 16, 15, 14, 13, 12, 11, 41, 42, 43, 44, 45, 46, 47, 48 } );
    compare( DentalBitset::Presets::anteriorTeeth(), { 13, 12, 11, 21, 22, 23, 33, 32, 31, 41, 42, 43 } );
    compare( DentalBitset::Presets::posteriorTeeth(), { 18, 17, 16, 15, 14, 24, 25, 26, 27, 28,
                                                        38, 37, 36, 35, 34, 44, 45, 46, 47, 48 } );
    compare(
        DentalBitset::Presets::jawTeeth( JawType::Lower ),
        { 38, 37, 36, 35, 34, 33, 32, 31, 41, 42, 43, 44, 45, 46, 47, 48 } );
    compare(
        DentalBitset::Presets::jawTeeth( JawType::Upper ),
        { 18, 17, 16, 15, 14, 13, 12, 11, 21, 22, 23, 24, 25, 26, 27, 28 } );
    compare( DentalBitset::Presets::quadrantTeeth( JawQuadrant::LowerLeft ), { 38, 37, 36, 35, 34, 33, 32, 31 } );
    compare( DentalBitset::Presets::quadrantTeeth( JawQuadrant::LowerRight ), { 41, 42, 43, 44, 45, 46, 47, 48 } );
    compare( DentalBitset::Presets::quadrantTeeth( JawQuadrant::UpperLeft ), { 21, 22, 23, 24, 25, 26, 27, 28 } );
    compare( DentalBitset::Presets::quadrantTeeth( JawQuadrant::UpperRight ), { 18, 17, 16, 15, 14, 13, 12, 11 } );
    compare(
        DentalBitset::fromCustomRange( ToothID::fromFdi( 14 ), ToothID::fromFdi( 35 ) ),
        { 14, 13, 12, 11, 21, 22, 23, 24, 25, 26, 27, 28, 38, 37, 36, 35 } );
    compare(
        DentalBitset::fromCustomRange( ToothID::fromFdi( 35 ), ToothID::fromFdi( 14 ) ),
        { 14, 13, 12, 11, 21, 22, 23, 24, 25, 26, 27, 28, 38, 37, 36, 35 } );
}

TEST( SmileInspectorTests_DentalBitset, Json )
{
    // traversal order: tooth 21 (quadrant 2, UL) has its layers ordered mesially (descending bitIndex)
    std::vector<int> fdisVector = { 11, 111, 211, 321, 221, 121, 21, 31, 331, 731, 10031, 41 };
    std::set<int> fdis = { 11, 111, 211, 21, 121, 221, 321, 31, 331, 731, 10031, 41 }; // sorted by integer value
    DentalBitset bitset;
    for ( auto fdi : fdis )
    {
        bitset.insert( ToothID::fromFdi( fdi ) );
    }

    Json::Value json;
    json["DentalBitset"] = MLHelpers::JsonReflection::serializeObject( bitset );

    std::cout << json.toStyledString();

    DentalBitset bitsetOut;
    MLHelpers::JsonReflection::deserializeObject( bitsetOut, json["DentalBitset"] );

    std::vector<int> fdisVectorOut;
    for ( auto id : bitsetOut )
    {
        fdisVectorOut.push_back( id.fdi() );
    }
    ASSERT_EQ( fdisVector, fdisVectorOut );
}

#ifdef _WIN32
namespace
{

DentalBitset bitsetFromFdis( const std::vector<int>& fdis )
{
    DentalBitset bitset;
    for ( const int fdi : fdis )
        bitset.insert( ToothID::fromFdi( fdi ) );
    return bitset;
}

// Verifies that getNextToothId walks exactly through expectedOrder (given as FDI-with-bit values),
// that getPrevToothId is its exact inverse, and that the first/last elements have no prev/next.
// This is the order-sensitive contract relied upon by tooth navigation (see SI-3629).
void verifyNavigationOrder( const DentalBitset& bitset, const std::vector<int>& expectedOrder )
{
    ASSERT_FALSE( expectedOrder.empty() );

    for ( size_t i = 0; i + 1 < expectedOrder.size(); ++i )
    {
        const ToothID cur = ToothID::fromFdi( expectedOrder[i] );
        const ToothID next = DataModel::getNextToothId( cur, bitset );
        ASSERT_TRUE( next.isValid() ) << "expected a next tooth after fdi " << expectedOrder[i];
        ASSERT_EQ( next.fdi(), expectedOrder[i + 1] );
    }
    ASSERT_FALSE( DataModel::getNextToothId( ToothID::fromFdi( expectedOrder.back() ), bitset ).isValid() );

    for ( size_t i = expectedOrder.size() - 1; i > 0; --i )
    {
        const ToothID cur = ToothID::fromFdi( expectedOrder[i] );
        const ToothID prev = DataModel::getPrevToothId( cur, bitset );
        ASSERT_TRUE( prev.isValid() ) << "expected a previous tooth before fdi " << expectedOrder[i];
        ASSERT_EQ( prev.fdi(), expectedOrder[i - 1] );
    }
    ASSERT_FALSE( DataModel::getPrevToothId( ToothID::fromFdi( expectedOrder.front() ), bitset ).isValid() );
}

} // namespace

// a) Only normal teeth (single layer): traversal is plain left-to-right, the mesial flip is a no-op.
TEST( SmileInspectorTests_DentalBitset, GetNextPrevToothId_NormalTeethOnly )
{
    const DentalBitset bitset = bitsetFromFdis( { 13, 12, 11, 21, 22, 23 } );
    verifyNavigationOrder( bitset, { 13, 12, 11, 21, 22, 23 } );
}

// b) Normal teeth + pontics (bit1). On the right side (Q1) a column is tooth->pontic, on the left
// side (Q2) the order is reversed to pontic->tooth so the pontic stays mesial.
TEST( SmileInspectorTests_DentalBitset, GetNextPrevToothId_TeethWithPontics )
{
    // 12, p12, 11, p11 | p21, 21, p22, 22
    const DentalBitset bitset = bitsetFromFdis( { 12, 112, 11, 111, 21, 121, 22, 122 } );
    verifyNavigationOrder( bitset, { 12, 112, 11, 111, 121, 21, 122, 22 } );
}

// c) Normal teeth + pontics with gaps: a missing tooth column (12), a tooth without a pontic
// (13, 21), and a pontic without its tooth (22). Navigation must skip absent slots cleanly.
TEST( SmileInspectorTests_DentalBitset, GetNextPrevToothId_TeethAndPonticsWithGaps )
{
    // 13 | 11, p11 | 21 | p22(no tooth) | p23, 23
    const DentalBitset bitset = bitsetFromFdis( { 13, 11, 111, 21, 122, 23, 123 } );
    verifyNavigationOrder( bitset, { 13, 11, 111, 21, 122, 123, 23 } );
}

// d) Lower jaw with pontics: exercises Q3 (LL, no flip) vs Q4 (LR, flip), the lower-jaw counterparts
// of Q1/Q2, confirming the flip predicate behaves symmetrically across both jaws.
TEST( SmileInspectorTests_DentalBitset, GetNextPrevToothId_LowerJawWithPontics )
{
    // 32, p32, 31, p31 | p41, 41, p42, 42
    const DentalBitset bitset = bitsetFromFdis( { 32, 132, 31, 131, 41, 141, 42, 142 } );
    verifyNavigationOrder( bitset, { 32, 132, 31, 131, 141, 41, 142, 42 } );
}
#endif
