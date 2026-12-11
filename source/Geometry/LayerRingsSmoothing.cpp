#include "LayerRingsSmoothing.h"

#include "Utils/Logs.h"

namespace LayerRingsSmoothing
{

void smoothLayerRings(
    std::vector<std::vector<MR::Vector3f>>& layerRings, const Params& params, const std::vector<bool>& pinnedColumns )
{
    if ( layerRings.empty() )
    {
        Logs::warn( "smoothLayerRings: no rings, nothing to smooth" );
        return;
    }

    const int layerCount = (int)layerRings.size();
    const int columnCount = (int)layerRings[0].size();
    if ( columnCount < 3 )
    {
        Logs::warn( "smoothLayerRings: ring has fewer than 3 columns ({}), laplacian undefined", columnCount );
        return;
    }
    assert( pinnedColumns.empty() || (int)pinnedColumns.size() == columnCount );
    const std::vector<bool> pinned = pinnedColumns.empty() ? std::vector<bool>( columnCount, false ) : pinnedColumns;

    // keepVolume scales a harmonic by 1 - factor * lambda^2, lambda in [-2, 0]: past 0.25 the zigzag oscillates
    constexpr float cKeepVolumeMaxFactor = 0.25f;
    const float factor = params.keepVolume ? std::min( params.factor, cKeepVolumeMaxFactor ) : params.factor;
    if ( params.keepVolume && params.factor > cKeepVolumeMaxFactor )
    {
        Logs::warn(
            "smoothLayerRings: keepVolume requires factor <= {} for stability; clamping {} -> {}", cKeepVolumeMaxFactor,
            params.factor, factor );
    }

    std::vector<MR::Vector3f> delta( columnCount );
    for ( int layer = 1; layer < layerCount - 1; ++layer )
    {
        for ( int iteration = 0; iteration < params.iterations; ++iteration )
        {
            for ( int j = 0; j < columnCount; ++j )
            {
                if ( pinned[j] )
                {
                    delta[j] = MR::Vector3f();
                    continue;
                }
                const int prev = ( j - 1 + columnCount ) % columnCount;
                const int next = ( j + 1 ) % columnCount;
                const auto average = ( layerRings[layer][prev] + layerRings[layer][next] ) * 0.5f;
                delta[j] = ( average - layerRings[layer][j] ) * factor;
            }

            // the keep-volume correction takes the neighbours' displacements of the same snapshot, so it waits for all
            std::vector<MR::Vector3f> smoothed( columnCount );
            for ( int j = 0; j < columnCount; ++j )
            {
                if ( pinned[j] )
                {
                    smoothed[j] = layerRings[layer][j];
                    continue;
                }
                MR::Vector3f newPos = layerRings[layer][j] + delta[j];
                if ( params.keepVolume )
                {
                    const int prev = ( j - 1 + columnCount ) % columnCount;
                    const int next = ( j + 1 ) % columnCount;
                    newPos -= ( delta[prev] + delta[next] ) * 0.5f;
                }
                smoothed[j] = newPos;
            }
            layerRings[layer] = std::move( smoothed );
        }
    }
}

} // namespace LayerRingsSmoothing
