#include "Geometry/LayerRingsSmoothing.h"

#include <gtest/gtest.h>

namespace
{

constexpr int cColumnCount = 24;

// a circle of radius 10 whose odd columns stick out by bumpHeight
std::vector<MR::Vector3f> makeBumpyRing( const float height, const float bumpHeight )
{
    std::vector<MR::Vector3f> ring( cColumnCount );
    for ( int column = 0; column < cColumnCount; ++column )
    {
        const float angle = 2.f * MR::PI_F * float( column ) / float( cColumnCount );
        const float radius = 10.f + ( column % 2 == 1 ? bumpHeight : 0.f );
        ring[column] = { radius * std::cos( angle ), radius * std::sin( angle ), height };
    }
    return ring;
}

std::vector<std::vector<MR::Vector3f>> makeBumpyLayerRings()
{
    return {
        makeBumpyRing( 0.f, 1.f ), makeBumpyRing( -1.f, 1.f ), makeBumpyRing( -2.f, 1.f ), makeBumpyRing( -3.f, 1.f ) };
}

float meanRadius( const std::vector<MR::Vector3f>& ring )
{
    float radiusSum = 0.f;
    for ( const MR::Vector3f& point : ring )
        radiusSum += MR::Vector2f( point.x, point.y ).length();
    return radiusSum / float( ring.size() );
}

float bumpiness( const std::vector<MR::Vector3f>& ring )
{
    float maxDeviation = 0.f;
    const float averageRadius = meanRadius( ring );
    for ( const MR::Vector3f& point : ring )
        maxDeviation = std::max( maxDeviation, std::abs( MR::Vector2f( point.x, point.y ).length() - averageRadius ) );
    return maxDeviation;
}

// the largest step of a column's radius off the mean of its two neighbours, over the columns not pinned
float zigzagAmplitude( const std::vector<MR::Vector3f>& ring, const std::vector<bool>& pinnedColumns )
{
    const size_t columnCount = ring.size();
    const auto radiusAt = [&ring]( const size_t column )
    {
        return MR::Vector2f( ring[column].x, ring[column].y ).length();
    };
    float maxStep = 0.f;
    for ( size_t column = 0; column < columnCount; ++column )
    {
        if ( pinnedColumns[column] )
            continue;
        const float neighboursRadius =
            ( radiusAt( ( column + columnCount - 1 ) % columnCount ) + radiusAt( ( column + 1 ) % columnCount ) ) / 2.f;
        maxStep = std::max( maxStep, std::abs( radiusAt( column ) - neighboursRadius ) );
    }
    return maxStep;
}

} // namespace

TEST( SmileInspectorTests_LayerRingsSmoothing, FirstAndLastRingsAndPinnedColumnsStay )
{
    const auto originalRings = makeBumpyLayerRings();
    auto layerRings = originalRings;
    std::vector<bool> pinnedColumns( cColumnCount, false );
    pinnedColumns[3] = true;

    LayerRingsSmoothing::smoothLayerRings(
        layerRings, { .iterations = 5, .factor = 0.5f, .keepVolume = false }, pinnedColumns );

    EXPECT_EQ( layerRings.front(), originalRings.front() );
    EXPECT_EQ( layerRings.back(), originalRings.back() );
    for ( size_t layer = 1; layer + 1 < layerRings.size(); ++layer )
    {
        EXPECT_EQ( layerRings[layer][3], originalRings[layer][3] );
        // not bumpiness: the pinned column stands on a bump while the ring shrinks, so it strays further from the mean
        EXPECT_LT(
            zigzagAmplitude( layerRings[layer], pinnedColumns ),
            0.5f * zigzagAmplitude( originalRings[layer], pinnedColumns ) );
    }
}

TEST( SmileInspectorTests_LayerRingsSmoothing, KeepVolumeSmoothsTheBumpsAndShrinksTheRingLess )
{
    const auto originalRings = makeBumpyLayerRings();
    auto plainRings = originalRings;
    auto keptRings = originalRings;
    LayerRingsSmoothing::smoothLayerRings( plainRings, { .iterations = 20, .factor = 0.25f, .keepVolume = false } );
    LayerRingsSmoothing::smoothLayerRings( keptRings, { .iterations = 20, .factor = 0.25f, .keepVolume = true } );

    const float originalRadius = meanRadius( originalRings[1] );
    EXPECT_LT(
        std::abs( meanRadius( keptRings[1] ) - originalRadius ),
        std::abs( meanRadius( plainRings[1] ) - originalRadius ) );
    EXPECT_LT( bumpiness( keptRings[1] ), bumpiness( originalRings[1] ) );
}

TEST( SmileInspectorTests_LayerRingsSmoothing, KeepVolumeWithAFactorAboveTheBoundStillSmoothsTheZigzag )
{
    auto layerRings = makeBumpyLayerRings();
    LayerRingsSmoothing::smoothLayerRings( layerRings, { .iterations = 200, .factor = 1.f, .keepVolume = true } );

    for ( const MR::Vector3f& point : layerRings[1] )
        EXPECT_TRUE( std::isfinite( point.x ) && std::isfinite( point.y ) && std::isfinite( point.z ) );
    EXPECT_LT( bumpiness( layerRings[1] ), 0.01f );
}
