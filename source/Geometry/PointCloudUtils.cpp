#include "PointCloudUtils.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace PointCloudUtils
{

MR::PointCloud makePointCloudFromPts( const std::vector<MR::Vector3f>& pts )
{
    MR::PointCloud cloud;
    cloud.points.reserve( pts.size() );
    cloud.validPoints.resize( pts.size(), true );
    for ( size_t i = 0; i < pts.size(); ++i )
    {
        cloud.points.emplace_back( pts.at( i ) );
    }
    return cloud;
}

MR::Expected<std::vector<size_t>> farthestPointSampleDeterministic(
    const std::vector<MR::Vector3f>& pts, const size_t numSamples )
{
    if ( pts.empty() )
        return MR::unexpected( "Cannot run FPS on empty cloud." );

    if ( numSamples == 0 )
        return MR::unexpected( "numSamples must be > 0." );

    for ( size_t i = 0; i < pts.size(); ++i )
    {
        const auto& p = pts[i];
        if ( !std::isfinite( p.x ) || !std::isfinite( p.y ) || !std::isfinite( p.z ) )
            return MR::unexpected( "pts contains non-finite coordinate at index " + std::to_string( i ) );
    }

    const size_t nPoints = pts.size();
    const size_t numUnique = std::min( numSamples, nPoints );

    std::vector<size_t> selectedUnique;
    selectedUnique.reserve( numUnique );
    std::vector<bool> isSelected( nPoints, false );

    std::vector<float> minDistSq( nPoints, std::numeric_limits<float>::infinity() );

    auto squaredDistance = []( const MR::Vector3f& a, const MR::Vector3f& b ) -> MR::Expected<float>
    {
        const float distSq = ( a - b ).lengthSq();
        if ( !std::isfinite( distSq ) )
            return MR::unexpected( "squared distance overflow/underflow for finite input points." );
        return { distSq };
    };

    auto squaredNorm = []( const MR::Vector3f& p ) -> MR::Expected<float>
    {
        const float normSq = p.lengthSq();
        if ( !std::isfinite( normSq ) )
            return MR::unexpected( "squared norm overflow/underflow for finite input point." );
        return { normSq };
    };

    // Deterministic start: farthest point from origin (first index for ties, like np.argmax).
    size_t farthestIdx = 0;
    auto bestNormSqRes = squaredNorm( pts[0] );
    if ( !bestNormSqRes )
        return MR::unexpected( bestNormSqRes.error() );
    float bestNormSq = *bestNormSqRes;
    for ( size_t i = 1; i < nPoints; ++i )
    {
        auto normSqRes = squaredNorm( pts[i] );
        if ( !normSqRes )
            return MR::unexpected( normSqRes.error() );
        const float normSq = *normSqRes;
        if ( normSq > bestNormSq ) // strict > to keep first index on ties
        {
            bestNormSq = normSq;
            farthestIdx = i;
        }
    }

    for ( size_t i = 0; i < numUnique; ++i )
    {
        selectedUnique.push_back( farthestIdx );
        isSelected[farthestIdx] = true;

        const auto& centroid = pts[farthestIdx];
        for ( size_t j = 0; j < nPoints; ++j )
        {
            auto distSqRes = squaredDistance( pts[j], centroid );
            if ( !distSqRes )
                return MR::unexpected( distSqRes.error() );
            const float distSq = *distSqRes;
            if ( distSq < minDistSq[j] )
                minDistSq[j] = distSq;
        }

        if ( i + 1 >= numUnique )
            break;

        farthestIdx = nPoints; // invalid marker
        float bestMinDistSq = -std::numeric_limits<float>::infinity();
        for ( size_t j = 0; j < nPoints; ++j )
        {
            if ( isSelected[j] )
                continue;
            if ( minDistSq[j] > bestMinDistSq ) // strict > to keep first index on ties
            {
                bestMinDistSq = minDistSq[j];
                farthestIdx = j;
            }
        }
        if ( farthestIdx == nPoints )
            return MR::unexpected( "FPS internal error: failed to pick next unselected point." );
    }

    if ( numUnique == numSamples )
        return { std::move( selectedUnique ) };

    // If points are fewer than requested samples - cycle through already selected indices.
    std::vector<size_t> result;
    result.reserve( numSamples );
    result.insert( result.end(), selectedUnique.begin(), selectedUnique.end() );

    const size_t repeatCount = numSamples - numUnique;
    for ( size_t i = 0; i < repeatCount; ++i )
        result.push_back( selectedUnique[i % numUnique] );

    return { std::move( result ) };
}

} // namespace PointCloudUtils
