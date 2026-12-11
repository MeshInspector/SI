#include "DentalGeometry/GenerateGingiva.h"

#include "MRMesh/MRVector3.h"

#include <gtest/gtest.h>

#include <cmath>

namespace
{

constexpr int cMarginPointCount = 200;
constexpr float cMarginRadius = 4.f;
constexpr float cToothSpacing = 10.f;
constexpr float cBumpHeight = 0.5f;
constexpr float cBumpWidthDeg = 4.f;
// 45 degrees is where the middle tooth's buccal corner towards its right neighbour points
constexpr int cCornerSample = 25;
// both bumps sit on samples, 12 apart and symmetric about the corner direction, as on tooth 45 of SI-4073
constexpr int cBumpSampleOffset = 6;

float bumpAt( const float angleDeg, const float centerDeg )
{
    const float delta = ( angleDeg - centerDeg ) / cBumpWidthDeg;
    return std::exp( -0.5f * delta * delta );
}

// a circle; the middle tooth's one has two bumps facing its right neighbour, the left one higher by heightDifference
MR::Contour3f makeMargin( const float centerX, const bool withBumps, const float heightDifference )
{
    const float angleStepDeg = 360.f / cMarginPointCount;
    const float leftBumpDeg = ( cCornerSample - cBumpSampleOffset ) * angleStepDeg;
    const float rightBumpDeg = ( cCornerSample + cBumpSampleOffset ) * angleStepDeg;
    MR::Contour3f margin;
    for ( int sample = 0; sample < cMarginPointCount; ++sample )
    {
        const float angleDeg = sample * angleStepDeg;
        float radius = cMarginRadius;
        if ( withBumps )
            radius += ( cBumpHeight + 0.5f * heightDifference ) * bumpAt( angleDeg, leftBumpDeg ) +
                ( cBumpHeight - 0.5f * heightDifference ) * bumpAt( angleDeg, rightBumpDeg );
        const float angle = angleDeg * MR::PI_F / 180.f;
        margin.emplace_back( centerX + radius * std::cos( angle ), radius * std::sin( angle ), 0.f );
    }
    margin.push_back( margin.front() );
    return margin;
}

// a plain circle of pointCount points that repeats its first point at the end
MR::Contour3f makeCircleMargin( const float centerX, const int pointCount )
{
    MR::Contour3f margin;
    for ( int sample = 0; sample < pointCount; ++sample )
    {
        const float angle = 2.f * MR::PI_F * float( sample ) / float( pointCount );
        margin.emplace_back( centerX + cMarginRadius * std::cos( angle ), cMarginRadius * std::sin( angle ), 0.f );
    }
    margin.push_back( margin.front() );
    return margin;
}

// the corner of the middle tooth's grid between its buccal side and the side facing the right neighbour
MR::Vector3f findMiddleCorner( const float heightDifference, const float pivotSoftness )
{
    const MR::Contours3f margins{
        makeMargin( -cToothSpacing, false, 0.f ), makeMargin( 0.f, true, heightDifference ),
        makeMargin( cToothSpacing, false, 0.f ) };
    const MR::Vector2i gridResolution( 6, 6 );
    const auto grids = DentalUtils::prepareMarginGrids(
        margins, gridResolution, MR::Vector3f::plusZ(), false, nullptr, ArchPointOrdering::ByToothIndex,
        pivotSoftness );
    EXPECT_TRUE( grids.has_value() );
    if ( !grids || grids->size() != 3 )
        return {};
    return ( *grids )[1][gridResolution.x - 1];
}

} // namespace

TEST( SmileInspectorTests_MarginGridPivots, ExtremeVertexJumpsBetweenNearEqualPeaks )
{
    const float cornerShift = distance( findMiddleCorner( 0.004f, 0.f ), findMiddleCorner( -0.004f, 0.f ) );
    EXPECT_GT( cornerShift, 1.f );
}

TEST( SmileInspectorTests_MarginGridPivots, SoftPivotMovesLittleBetweenNearEqualPeaks )
{
    const float cornerShift = distance( findMiddleCorner( 0.004f, 0.05f ), findMiddleCorner( -0.004f, 0.05f ) );
    EXPECT_LT( cornerShift, 0.2f );
}

TEST( SmileInspectorTests_MarginGridPivots, SoftPivotStaysOnASinglePeak )
{
    const MR::Vector3f extremeCorner = findMiddleCorner( 0.3f, 0.f );
    const MR::Vector3f softCorner = findMiddleCorner( 0.3f, 0.05f );
    EXPECT_LT( distance( extremeCorner, softCorner ), 0.1f );
}

TEST( SmileInspectorTests_MarginGridPivots, SoftPivotMovesSmoothlyAsSecondPeakRises )
{
    constexpr float cSoftness = 0.05f;
    constexpr int cStepCount = 200;
    // the lower peak crosses the 3x softness window edge halfway through
    constexpr float cFirstDifference = 0.2f;
    constexpr float cLastDifference = 0.1f;
    MR::Vector3f prevCorner = findMiddleCorner( cFirstDifference, cSoftness );
    float maxStepShift = 0.f;
    for ( int step = 1; step <= cStepCount; ++step )
    {
        const float heightDifference =
            cFirstDifference + ( cLastDifference - cFirstDifference ) * float( step ) / cStepCount;
        const MR::Vector3f corner = findMiddleCorner( heightDifference, cSoftness );
        maxStepShift = std::max( maxStepShift, distance( prevCorner, corner ) );
        prevCorner = corner;
    }
    EXPECT_LT( maxStepShift, 0.01f );
}

TEST( SmileInspectorTests_MarginGridPivots, GridsMoveWithTheirMarginsFarFromTheOrigin )
{
    // the repeated first point must not pull a centre towards it, by more on a margin of fewer points
    const MR::Vector3f farAway( 300.f, 200.f, 0.f );
    const MR::Contours3f margins{
        makeCircleMargin( -cToothSpacing, 40 ), makeCircleMargin( 0.f, 200 ), makeCircleMargin( cToothSpacing, 40 ) };
    MR::Contours3f movedMargins = margins;
    for ( MR::Contour3f& margin : movedMargins )
        for ( MR::Vector3f& point : margin )
            point += farAway;
    const MR::Vector2i gridResolution( 6, 6 );
    const auto grids = DentalUtils::prepareMarginGrids(
        margins, gridResolution, MR::Vector3f::plusZ(), false, nullptr, ArchPointOrdering::ByToothIndex, 0.f );
    const auto movedGrids = DentalUtils::prepareMarginGrids(
        movedMargins, gridResolution, MR::Vector3f::plusZ(), false, nullptr, ArchPointOrdering::ByToothIndex, 0.f );
    ASSERT_TRUE( grids.has_value() && movedGrids.has_value() );
    ASSERT_EQ( grids->size(), movedGrids->size() );
    for ( size_t gridIndex = 0; gridIndex < grids->size(); ++gridIndex )
    {
        ASSERT_EQ( ( *grids )[gridIndex].size(), ( *movedGrids )[gridIndex].size() );
        for ( size_t pointIndex = 0; pointIndex < ( *grids )[gridIndex].size(); ++pointIndex )
            EXPECT_LT(
                distance( ( *movedGrids )[gridIndex][pointIndex] - farAway, ( *grids )[gridIndex][pointIndex] ), 1e-3f )
                << gridIndex << " " << pointIndex;
    }
}
