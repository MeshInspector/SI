#include "DataModel/DentalContainerThreadSafe.h"

#include <gtest/gtest.h>
#include <tbb/parallel_for_each.h>

TEST( SmileInspectorTests_DentalContainerThreadSafe, MultithreadedAccess )
{
    DentalContainer<std::string> dentalContainer;
    DentalContainerThreadSafe<std::string> tsContainer( dentalContainer );

    const int count = 10000;

    tbb::parallel_for(
        0, count, [&tsContainer]( const int& index )
        { tsContainer.set( ToothID::fromIndex( index ), std::to_string( index ) ); } );

    for ( int i = 0; i < count; ++i )
    {
        ASSERT_EQ( tsContainer.get( ToothID::fromIndex( i ) ), std::to_string( i ) );
    }

    tbb::parallel_for(
        0, count, [&tsContainer]( const int& index ) { tsContainer.remove( ToothID::fromIndex( index ) ); } );

    ASSERT_TRUE( tsContainer.empty() );
}
