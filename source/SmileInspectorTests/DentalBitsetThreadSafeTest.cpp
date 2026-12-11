#include "DataModel/DentalBitset.h"
#include "DataModel/DentalBitsetThreadSafe.h"
#include "DataModel/ToothId.h"

#include <gtest/gtest.h>
#include <tbb/parallel_for.h>

TEST( SmileInspectorTests_DentalBitsetThreadSafe, MultithreadedAccess )
{
    DentalBitset bitset;
    DentalBitsetThreadSafe tsBitset( bitset );

    const int count = 10000;

    tbb::parallel_for( 0, count, [&tsBitset]( const int& index ) { tsBitset.insert( ToothID::fromIndex( index ) ); } );

    for ( int i = 0; i < count; ++i )
    {
        ASSERT_TRUE( tsBitset[ToothID::fromIndex( i )] );
    }

    tbb::parallel_for( 0, count, [&tsBitset]( const int& index ) { tsBitset.remove( ToothID::fromIndex( index ) ); } );

    ASSERT_TRUE( tsBitset.empty() );
}
