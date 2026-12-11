#include "VoxelsHash.h"

#include "Utils/Logs.h"
#include "Utils/sha256utils.h"

#include "MRMesh/MRVolumeIndexer.h"
#include "MRVoxels/MRFloatGrid.h"
#include "MRVoxels/MRVDBConversions.h"
#include "MRVoxels/MRVDBFloatGrid.h"
#include "MRVoxels/MRVoxelsVolume.h"

#include <openvdb/openvdb.h>

MR::Expected<std::string> calculateVoxelsHash( const MR::VdbVolume& volume, const size_t bufSize )
{
    SHA256Accumulator sha256Accum;
    if ( !sha256Accum.init() )
    {
        Logs::error( "Failed init" );
        return MR::unexpected( "Failed sha256 accumulator" );
    }

    const MR::OpenVdbFloatGrid& data = *volume.data;
    auto accessor = data.getConstAccessor();

    const MR::VolumeIndexer indexer( volume.dims );

    // Buffer must be quite big for effective parallelization.
    // Thus it must not be on stack.
    std::vector<float> buf;
    buf.resize( indexer.endId() );
    constexpr size_t bufElementSize = sizeof( float );

    float* const p = buf.data();

    const MR::VoxelId vStart( size_t( 0 ) ); //        = 0_vox;
    const MR::VoxelId vEnd = indexer.endId();
    for ( MR::VoxelId v = vStart; v < vEnd; v += bufSize )
    {
        const size_t blockSize = std::min( size_t( vEnd - v ), bufSize );
        tbb::enumerable_thread_specific accessorPerThread( accessor );

        tbb::parallel_for(
            tbb::blocked_range<size_t>( 0, blockSize, 1 ),
            [&]( const tbb::blocked_range<size_t>& range )
            {
                auto& accessorLocal = accessorPerThread.local(); // as in  MR::vdbVolumeToSimpleVolume()
                for ( size_t i = range.begin(); i != range.end(); ++i )
                {
                    auto coord = indexer.toPos( v + i );
                    *( p + i ) = accessorLocal.getValue( openvdb::Coord( coord.x, coord.y, coord.z ) );
                }
            } );

        sha256Accum.addData( buf.data(), blockSize * bufElementSize );
    }

    if ( auto mayBeHash = sha256Accum.finalize() )
    {
        return std::move( mayBeHash.value() );
    }
    else
    {
        Logs::error( "Failed to get hash from sha256 accumulator" );
        return MR::unexpected( "Failed to get hash from sha256 accumulator" );
    }
}

MR::Expected<std::string> calculateVoxelsHashAlt( const MR::VdbVolume& volume )
{
    // Doing a copy is not nice.
    // It is better to use calculateVoxelsHash() that uses buffer of much smaller size.
    if ( auto maybeSimpleVolume = MR::vdbVolumeToSimpleVolume( volume ) )
    {
        auto& dataContainer = maybeSimpleVolume.value().data;

        void* data = dataContainer.data();
        size_t size = dataContainer.size() * sizeof( *dataContainer.data() );

        if ( auto mayBeHash = calculateSHA256( data, size ) )
        {
            return std::move( mayBeHash.value() );
        }
        else
        {
            return MR::unexpected( "Failed to calculate hash" );
        }
    }
    else
    {
        return MR::unexpected( maybeSimpleVolume.error() );
    }
}
