#include "DataModel/DentalBitset.h"
#include "DataModel/DentalContainer.h"
#include "DataModel/ToothId.h"

#include "Utils/JsonReflections.h"

#include <gtest/gtest.h>
#include <tbb/parallel_for_each.h>

#include <algorithm>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

TEST( SmileInspectorTests_DentalContainer, Association )
{
    DentalContainer<int> c;
    ASSERT_TRUE( c.empty() );
    c[ToothID::fromFdi( 18 )];
    ASSERT_FALSE( c.empty() );
    ASSERT_EQ( c.count(), 1 );
    c[ToothID::fromFdi( 11 )] = 111;
    c[ToothID::fromFdi( 18 )] = 666;
    c[ToothID::fromFdi( 118 )] = 777;
    c[ToothID::fromFdi( 248 )] = 888;
    ASSERT_EQ( c[ToothID::fromFdi( 11 )], 111 );
    ASSERT_EQ( c[ToothID::fromFdi( 18 )], 666 );
    ASSERT_EQ( c[ToothID::fromFdi( 118 )], 777 );
    ASSERT_EQ( c[ToothID::fromFdi( 248 )], 888 );
    ASSERT_EQ( c.count(), 4 );
    const DentalContainer<int> cc = c;
    ASSERT_EQ( cc[ToothID::fromFdi( 11 )], 111 );
    ASSERT_EQ( cc[ToothID::fromFdi( 18 )], 666 );
    ASSERT_EQ( cc[ToothID::fromFdi( 118 )], 777 );
    ASSERT_EQ( cc[ToothID::fromFdi( 248 )], 888 );
    ASSERT_EQ( cc.count(), 4 );
}

TEST( SmileInspectorTests_DentalContainer, Equals )
{
    DentalContainer<std::string> container1;
    DentalContainer<std::string> container2;

    container1.fill( "Default" );
    container2.fill( "Default" );

    container1[ToothID::fromIndex( 0 )] = "Value0";
    container1[ToothID::fromIndex( 1 )] = "Value1";
    container1[ToothID::fromIndex( 2 )] = "Value2";

    container2[ToothID::fromIndex( 0 )] = "Value0";
    container2[ToothID::fromIndex( 1 )] = "Value1";
    container2[ToothID::fromIndex( 2 )] = "Value2";

    ASSERT_EQ( container1, container2 );

    container2[ToothID::fromIndex( 2 )] = "DifferentValue";

    ASSERT_NE( container1, container2 );

    container2[ToothID::fromIndex( 2 )] = "Value2";

    ASSERT_EQ( container1, container2 );

    container1.remove( ToothID::fromIndex( 1 ) );

    ASSERT_NE( container1, container2 );
}

TEST( SmileInspectorTests_DentalContainer, BitOperations )
{
    DentalContainer<std::string> container1;
    DentalContainer<std::string> container2;
    DentalBitset bitset1;
    DentalBitset bitset2;

    container1.fill( "Default" );
    container2.fill( "Default" );

    container1[ToothID::fromIndex( 0 )] = "Value0";
    container1[ToothID::fromIndex( 1 )] = "Value1";
    container1[ToothID::fromIndex( 2 )] = "Value2";

    container2[ToothID::fromIndex( 0 )] = "Value0";
    container2[ToothID::fromIndex( 1 )] = "Value1";
    container2[ToothID::fromIndex( 2 )] = "Value2";

    bitset1.insert( ToothID::fromIndex( 0 ) );
    bitset1.insert( ToothID::fromIndex( 1 ) );

    bitset2.insert( ToothID::fromIndex( 1 ) );
    bitset2.insert( ToothID::fromIndex( 2 ) );

    container1 &= bitset1;
    ASSERT_EQ( container1[ToothID::fromIndex( 0 )], "Value0" );
    ASSERT_EQ( container1[ToothID::fromIndex( 1 )], "Value1" );
    ASSERT_NE( container1[ToothID::fromIndex( 2 )], "Value2" );

    DentalContainer<std::string> container3 = container2 & bitset2;
    ASSERT_EQ( container3[ToothID::fromIndex( 1 )], "Value1" );
    ASSERT_EQ( container3[ToothID::fromIndex( 2 )], "Value2" );
    ASSERT_NE( container3[ToothID::fromIndex( 0 )], "Value0" );

    ASSERT_EQ( container2[ToothID::fromIndex( 0 )], "Value0" );
    ASSERT_EQ( container2[ToothID::fromIndex( 1 )], "Value1" );
    ASSERT_EQ( container2[ToothID::fromIndex( 2 )], "Value2" );
}

TEST( SmileInspectorTests_DentalContainer, Union )
{
    DentalContainer<std::string> left;
    left[ToothID::fromFdi( 11 )] = "left11";
    left[ToothID::fromFdi( 12 )] = "left12";
    DentalContainer<std::string> right;
    right[ToothID::fromFdi( 12 )] = "right12";
    right[ToothID::fromFdi( 21 )] = "right21";

    const DentalContainer<std::string> both = left | right;
    ASSERT_EQ( both.count(), 3 );
    ASSERT_EQ( both.index(), left.index() | right.index() );
    ASSERT_EQ( both[ToothID::fromFdi( 11 )], "left11" );
    // where both have the id, the right one wins, as with |=
    ASSERT_EQ( both[ToothID::fromFdi( 12 )], "right12" );
    ASSERT_EQ( both[ToothID::fromFdi( 21 )], "right21" );

    DentalContainer<std::string> assigned = left;
    assigned |= right;
    ASSERT_EQ( both, assigned );

    // the operands stay as they were
    ASSERT_EQ( left.count(), 2 );
    ASSERT_EQ( left[ToothID::fromFdi( 12 )], "left12" );
    ASSERT_EQ( right.count(), 2 );
    ASSERT_EQ( right[ToothID::fromFdi( 12 )], "right12" );

    const DentalContainer<std::string> empty;
    ASSERT_EQ( left | empty, left );
    ASSERT_EQ( empty | right, right );
    ASSERT_TRUE( ( empty | empty ).empty() );
}

TEST( SmileInspectorTests_DentalContainer, Fill )
{
    DentalContainer<std::string> container;

    container[ToothID::fromIndex( 0 )];
    container[ToothID::fromIndex( 1 )];
    container[ToothID::fromIndex( 2 )];

    container.fill( "FilledValue" );

    ASSERT_EQ( container[ToothID::fromIndex( 0 )], "FilledValue" );
    ASSERT_EQ( container[ToothID::fromIndex( 1 )], "FilledValue" );
    ASSERT_EQ( container[ToothID::fromIndex( 2 )], "FilledValue" );
}

TEST( SmileInspectorTests_DentalContainer, RemoveById )
{
    DentalContainer<std::string> container;

    container[ToothID::fromIndex( 0 )] = "Value0";
    container[ToothID::fromIndex( 1 )] = "Value1";
    container[ToothID::fromIndex( 2 )] = "Value2";

    container.remove( ToothID::fromIndex( 1 ) );
    ASSERT_FALSE( container.index()[ToothID::fromIndex( 1 )] );

    ASSERT_EQ( container[ToothID::fromIndex( 0 )], "Value0" );
    ASSERT_NE( container[ToothID::fromIndex( 1 )], "Value1" );
    ASSERT_EQ( container[ToothID::fromIndex( 2 )], "Value2" );
}

TEST( SmileInspectorTests_DentalContainer, RemoveByBitset )
{
    DentalContainer<std::string> container;

    container[ToothID::fromIndex( 0 )] = "Value0";
    container[ToothID::fromIndex( 1 )] = "Value1";
    container[ToothID::fromIndex( 2 )] = "Value2";

    DentalBitset bitset;
    bitset.insert( ToothID::fromIndex( 0 ) );
    bitset.insert( ToothID::fromIndex( 2 ) );

    container.remove( bitset );
    ASSERT_FALSE( container.index()[ToothID::fromIndex( 0 )] );
    ASSERT_FALSE( container.index()[ToothID::fromIndex( 2 )] );

    ASSERT_NE( container[ToothID::fromIndex( 0 )], "Value0" );
    ASSERT_EQ( container[ToothID::fromIndex( 1 )], "Value1" );
    ASSERT_NE( container[ToothID::fromIndex( 2 )], "Value2" );
}

TEST( SmileInspectorTests_DentalContainer, IteratorBeginEnd )
{
    DentalContainer<std::string> container;

    container[ToothID::fromIndex( 0 )] = "Value0";
    container[ToothID::fromIndex( 1 )] = "Value1";
    container[ToothID::fromIndex( 2 )] = "Value2";

    auto it = container.begin();
    auto end = container.end();

    ASSERT_NE( it, end );
    ASSERT_EQ( ( *it ).id(), ToothID::fromIndex( 0 ) );
    ASSERT_EQ( *( *it ), "Value0" );
    ASSERT_EQ( it.id(), ToothID::fromIndex( 0 ) );
    ASSERT_EQ( it.value(), "Value0" );
    ++it;
    ASSERT_NE( it, end );
    ASSERT_EQ( ( *it ).id(), ToothID::fromIndex( 1 ) );
    ASSERT_EQ( *( *it ), "Value1" );
    ASSERT_EQ( it.id(), ToothID::fromIndex( 1 ) );
    ASSERT_EQ( it.value(), "Value1" );
    ++it;
    ASSERT_NE( it, end );
    ASSERT_EQ( ( *it ).id(), ToothID::fromIndex( 2 ) );
    ASSERT_EQ( *( *it ), "Value2" );
    ASSERT_EQ( it.id(), ToothID::fromIndex( 2 ) );
    ASSERT_EQ( it.value(), "Value2" );
    ++it;
    ASSERT_EQ( it, end );
}

TEST( SmileInspectorTests_DentalContainer, ConstIteratorBeginEnd )
{
    DentalContainer<std::string> container;

    container[ToothID::fromIndex( 0 )] = "Value0";
    container[ToothID::fromIndex( 1 )] = "Value1";
    container[ToothID::fromIndex( 2 )] = "Value2";

    const DentalContainer<std::string> constContainer = container;

    auto it = constContainer.begin();
    auto end = constContainer.end();

    ASSERT_NE( it, end );
    ASSERT_EQ( ( *it ).id(), ToothID::fromIndex( 0 ) );
    ASSERT_EQ( *( *it ), "Value0" );
    ASSERT_EQ( it.id(), ToothID::fromIndex( 0 ) );
    ASSERT_EQ( it.value(), "Value0" );
    ++it;
    ASSERT_NE( it, end );
    ASSERT_EQ( ( *it ).id(), ToothID::fromIndex( 1 ) );
    ASSERT_EQ( *( *it ), "Value1" );
    ASSERT_EQ( it.id(), ToothID::fromIndex( 1 ) );
    ASSERT_EQ( it.value(), "Value1" );
    ++it;
    ASSERT_NE( it, end );
    ASSERT_EQ( ( *it ).id(), ToothID::fromIndex( 2 ) );
    ASSERT_EQ( *( *it ), "Value2" );
    ASSERT_EQ( it.id(), ToothID::fromIndex( 2 ) );
    ASSERT_EQ( it.value(), "Value2" );
    ++it;
    ASSERT_EQ( it, end );
}

TEST( SmileInspectorTests_DentalContainer, IteratorUpdate )
{
    DentalContainer<std::string> container;

    container[ToothID::fromIndex( 0 )] = "Value0";
    container[ToothID::fromIndex( 1 )] = "Value1";
    container[ToothID::fromIndex( 2 )] = "Value2";

    for ( auto it : container.range() )
    {
        ( *it ) = ( *it ) + std::to_string( it.id().fdi() );
    }

    auto it = container.begin();
    auto end = container.end();

    ASSERT_NE( it, end );
    ASSERT_EQ( ( *it ).id(), ToothID::fromIndex( 0 ) );
    ASSERT_EQ( *( *it ), "Value018" );
    ++it;
    ASSERT_NE( it, end );
    ASSERT_EQ( ( *it ).id(), ToothID::fromIndex( 1 ) );
    ASSERT_EQ( *( *it ), "Value117" );
    ++it;
    ASSERT_NE( it, end );
    ASSERT_EQ( ( *it ).id(), ToothID::fromIndex( 2 ) );
    ASSERT_EQ( *( *it ), "Value216" );
    ++it;
    ASSERT_EQ( it, end );
}

TEST( SmileInspectorTests_DentalContainer, IteratorDirection )
{
    DentalContainer<std::string> container;
    // tooth 48 is in quadrant 4 (LR), so its layers are ordered mesially (descending bitIndex): 1448, 448, 48
    std::vector<int> fdis = { 18, 118, 218, 11, 211, 511, 100011, 1448, 448, 48 };
    std::vector<int> sortedFdis = fdis;
    std::sort( sortedFdis.begin(), sortedFdis.end() );

    for ( const int fdi : sortedFdis )
    {
        container[ToothID::fromFdi( fdi )] = "Value" + std::to_string( fdi );
    }

    auto fdiIt = fdis.begin();
    for ( const auto it : container )
    {
        ASSERT_EQ( it.id().fdi(), *( fdiIt++ ) );
    }
}

TEST( SmileInspectorTests_DentalContainer, RangeReverseDirection )
{
    DentalContainer<std::string> container;
    // tooth 48 is in quadrant 4 (LR), so its layers are ordered mesially (descending bitIndex): 1448, 448, 48
    std::vector<int> fdis = { 18, 118, 218, 11, 211, 511, 100011, 1448, 448, 48 };
    std::vector<int> sortedFdis = fdis;
    std::sort( sortedFdis.begin(), sortedFdis.end() );

    for ( const int fdi : sortedFdis )
    {
        container[ToothID::fromFdi( fdi )] = "Value" + std::to_string( fdi );
    }

    auto fdiIt = fdis.rbegin();
    for ( const auto& it : container.rangeReversed() )
    {
        ASSERT_EQ( it.id().fdi(), *( fdiIt++ ) );
    }
}

TEST( SmileInspectorTests_DentalContainer, RangeBitOrderedDirection )
{
    DentalContainer<std::string> container;
    std::vector<int> fdis = { 18, 11, 48, 118, 218, 211, 448, 511, 1448, 100011 };
    std::vector<int> sortedFdis = fdis;
    std::sort( sortedFdis.begin(), sortedFdis.end() );

    for ( const int fdi : sortedFdis )
    {
        container[ToothID::fromFdi( fdi )] = "Value" + std::to_string( fdi );
    }

    auto fdiIt = fdis.begin();
    for ( const auto& it : container.rangeBitOrdered() )
    {
        ASSERT_EQ( it.id().fdi(), *( fdiIt++ ) );
    }
}

TEST( SmileInspectorTests_DentalContainer, RangeBitOrderedReversedDirection )
{
    DentalContainer<std::string> container;
    std::vector<int> fdis = { 18, 11, 48, 118, 218, 211, 448, 511, 1448, 100011 };
    std::vector<int> sortedFdis = fdis;
    std::sort( sortedFdis.begin(), sortedFdis.end() );

    for ( const int fdi : sortedFdis )
    {
        container[ToothID::fromFdi( fdi )] = "Value" + std::to_string( fdi );
    }

    auto fdiIt = fdis.rbegin();
    for ( const auto& it : container.rangeBitOrderedReversed() )
    {
        ASSERT_EQ( it.id().fdi(), *( fdiIt++ ) );
    }
}

TEST( SmileInspectorTests_DentalContainer, RangeForBitDirection )
{
    DentalContainer<std::string> container;
    std::vector<int> fdis = { 18, 11, 248, 118, 218, 211, 448, 232, 1448, 100011 };
    std::vector<int> sortedFdis = fdis;
    std::sort( sortedFdis.begin(), sortedFdis.end() );

    for ( const int fdi : sortedFdis )
    {
        container[ToothID::fromFdi( fdi )] = "Value" + std::to_string( fdi );
    }

    for ( const auto& it : container.rangeForBit( 2 ) )
    {
        ASSERT_EQ( it.id().bitIndex(), 2 );
    }
    for ( const auto& it : container.rangeForBitReversed( 2 ) )
    {
        ASSERT_EQ( it.id().bitIndex(), 2 );
    }
    ASSERT_EQ( std::distance( container.rangeForBit( 2 ).begin(), container.rangeForBit( 2 ).end() ), 4 );
    ASSERT_EQ(
        std::distance( container.rangeForBitReversed( 2 ).begin(), container.rangeForBitReversed( 2 ).end() ), 4 );
}

TEST( SmileInspectorTests_DentalContainer, Parallel )
{
    DentalContainer<std::string> currentRange;
    for ( int i = 0; i < 1000; i += 5 )
    {
        currentRange[ToothID::fromIndex( i )] = std::to_string( i );
    }
    std::vector<std::string> nextRange( 1000 );
    tbb::parallel_for_each(
        currentRange.begin(), currentRange.end(),
        [&nextRange]( const auto& it ) { nextRange[it.id().index()] = *it; } );
    for ( auto it = nextRange.begin(); it != nextRange.end(); ++it )
    {
        if ( !it->empty() )
        {
            ASSERT_EQ(
                currentRange[ToothID::fromIndex( static_cast<int>( std::distance( nextRange.begin(), it ) ) )], *it );
        }
    }
}

TEST( SmileInspectorTests_DentalContainer, Json )
{
    DentalContainer<std::string> container;
    std::vector<int> fdis = { 18, 11, 248, 118, 218, 211, 448, 232, 1448, 100011 };
    for ( const int fdi : fdis )
    {
        container[ToothID::fromFdi( fdi )] = "Value" + std::to_string( fdi );
    }

    Json::Value json;
    json["DentalContainer"] = MLHelpers::JsonReflection::serializeObject( container );

    std::cout << json.toStyledString();

    DentalContainer<std::string> containerOut;
    MLHelpers::JsonReflection::deserializeObject( containerOut, json["DentalContainer"] );

    ASSERT_EQ( container, containerOut );
    /*
    container.clear();
    for ( const auto it : DentalBitset::Presets::allTeeth() )
    {
        container[it] = "Exist";
    }
    container[ToothID::fromFdi( 18 )] = "NotExist";
    container[ToothID::fromFdi( 28 )] = "NotExist";
    container[ToothID::fromFdi( 38 )] = "NotExist";
    container[ToothID::fromFdi( 48 )] = "NotExist";
    json["DentalContainer"] = MLHelpers::JsonReflection::serializeObject( container );
    std::cout << json.toStyledString();
*/
}
