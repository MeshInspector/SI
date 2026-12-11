#include "DentalGeometry/RealGingiva/MarginCorrection.h"
#include "DentalGeometry/RealGingiva/MarginRings.h"

#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRegularGridMesh.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

namespace
{

constexpr size_t cGridSide = 33;
constexpr float cGridStep = 0.5f;
constexpr float cHoleRadius = 3.2f;
constexpr float cToothRadius = 3.f;
constexpr float cEps = 1e-4f;

const ToothID cTooth = ToothID::fromFdi( 11 );
const ToothID cToothWithoutMesh = ToothID::fromFdi( 21 );

MR::Vector3f gridPoint( const size_t column, const size_t row )
{
    const float halfSide = 0.5f * cGridStep * float( cGridSide - 1 );
    return { cGridStep * float( column ) - halfSide, cGridStep * float( row ) - halfSide, 0.f };
}

// a flat scan round a tooth standing up through a hole in it, the rim of the hole stepping along the grid
struct ScanRoundTooth
{
    MR::Mesh scanMesh;
    MR::Mesh toothMesh = MR::makeUVSphere( cToothRadius, 32, 32 );
    MR::VertBitSet rimVerts;
    DentalContainer<const MR::Mesh*> toothMeshes;
    DentalContainer<MR::AffineXf3f> toothXfs;

    ScanRoundTooth()
    {
        auto grid = MR::makeRegularGridMesh(
            cGridSide, cGridSide, []( const size_t column, const size_t row )
            { return gridPoint( column, row ).length() >= cHoleRadius; }, gridPoint );
        scanMesh = std::move( *grid );
        rimVerts.resize( scanMesh.topology.vertSize() );
        for ( const MR::EdgeLoop& hole : MR::findRightBoundary( scanMesh.topology ) )
            for ( const MR::EdgeId e : hole )
                if ( const MR::VertId v = scanMesh.topology.org( e ); scanMesh.points[v].length() < 2.f * cHoleRadius )
                    rimVerts.set( v );
        toothMeshes[cTooth] = &toothMesh;
        toothXfs[cTooth] = MR::AffineXf3f();
    }

    RealGingiva::MarginCorrection correct( const DataModel::MarginCorrectionParams& params )
    {
        DentalContainer<MR::VertBitSet> marginVerts;
        marginVerts[cTooth] = rimVerts;
        const RealGingiva::RingLabels labels = RealGingiva::labelRingVerts( scanMesh.topology, marginVerts );
        return RealGingiva::correctMargins( scanMesh, labels, toothMeshes, toothXfs, params );
    }
};

float outerRimRadius( const MR::Mesh& mesh, const MR::VertBitSet& rimVerts )
{
    float radius = 0.f;
    for ( const MR::VertId v : rimVerts )
        radius = std::max( radius, mesh.points[v].length() );
    return radius;
}

} // namespace

TEST( SmileInspectorTests_MarginCorrection, TaubinKeepsTheEndsOfAnOpenContourAndFlattensItsZigzag )
{
    MR::Contour3f zigzag;
    for ( int pointIndex = 0; pointIndex <= 20; ++pointIndex )
        zigzag.emplace_back( float( pointIndex ), pointIndex % 2 == 0 ? 0.f : 0.2f, 0.f );
    const MR::Contour3f zigzagBefore = zigzag;
    GeometryUtils::smoothContourTaubin( zigzag, 10, false );

    EXPECT_EQ( zigzag.front(), zigzagBefore.front() );
    EXPECT_EQ( zigzag.back(), zigzagBefore.back() );
    // away from the ends, whose neighbours are held, the zigzag is half as high at least
    for ( size_t pointIndex = 5; pointIndex + 5 < zigzag.size(); ++pointIndex )
        EXPECT_LT( std::abs( zigzag[pointIndex].y - 0.1f ), 0.05f ) << pointIndex;
}

TEST( SmileInspectorTests_MarginCorrection, TaubinHardlyShrinksAClosedContour )
{
    MR::Contour3f circle;
    for ( int pointIndex = 0; pointIndex < 40; ++pointIndex )
    {
        const float angle = 2.f * MR::PI_F * float( pointIndex ) / 40.f;
        circle.emplace_back( 10.f * std::cos( angle ), 10.f * std::sin( angle ), 0.f );
    }
    GeometryUtils::smoothContourTaubin( circle, 20, true );
    for ( const MR::Vector3f& point : circle )
        EXPECT_NEAR( point.length(), 10.f, 0.1f );
}

TEST( SmileInspectorTests_MarginCorrection, SmoothingOffLeavesTheScanAsItIs )
{
    ScanRoundTooth disabledScan;
    const MR::VertCoords pointsBefore = disabledScan.scanMesh.points;
    DataModel::MarginCorrectionParams disabledParams;
    disabledParams.enabled = false;
    EXPECT_EQ( disabledScan.correct( disabledParams ).movedRingVertCount, 0 );
    EXPECT_EQ( disabledScan.scanMesh.points, pointsBefore );

    ScanRoundTooth noPassesScan;
    DataModel::MarginCorrectionParams noPassesParams;
    noPassesParams.smoothIterations = 0;
    EXPECT_EQ( noPassesScan.correct( noPassesParams ).movedRingVertCount, 0 );
    EXPECT_EQ( noPassesScan.scanMesh.points, pointsBefore );
}

TEST( SmileInspectorTests_MarginCorrection, RingGoesIntoItsToothByAtMostMaxShiftAndTheScanBeyondTheBandStays )
{
    ScanRoundTooth scan;
    const MR::VertCoords pointsBefore = scan.scanMesh.points;
    const float rimRadiusBefore = outerRimRadius( scan.scanMesh, scan.rimVerts );
    const DataModel::MarginCorrectionParams params;
    const RealGingiva::MarginCorrection correction = scan.correct( params );
    ASSERT_GT( correction.movedRingVertCount, 0 );
    EXPECT_LE( correction.maxRingShift, params.maxShift + cEps );

    for ( const MR::VertId v : scan.rimVerts )
    {
        EXPECT_LE( ( scan.scanMesh.points[v] - pointsBefore[v] ).length(), params.maxShift + cEps ) << v;
        // nearer to the tooth than before, and never deeper in it than the clearance
        const float radiusBefore = pointsBefore[v].length();
        const float radiusAfter = scan.scanMesh.points[v].length();
        EXPECT_LE( radiusAfter, radiusBefore + cEps ) << v;
        // the sphere is faceted, so its surface runs a little inside the radius
        EXPECT_GE( radiusAfter, cToothRadius - params.toothClearance - 0.1f ) << v;
    }
    // the band is measured along the scan, so it reaches no farther than the same distance in a straight line
    const float bandReach = rimRadiusBefore + params.blendRadius + cGridStep;
    for ( const MR::VertId v : scan.scanMesh.topology.getValidVerts() )
        if ( pointsBefore[v].length() > bandReach )
            ASSERT_EQ( scan.scanMesh.points[v], pointsBefore[v] ) << v;
}

TEST( SmileInspectorTests_MarginCorrection, MaxShiftCapsEveryRingVertex )
{
    ScanRoundTooth scan;
    const MR::VertCoords pointsBefore = scan.scanMesh.points;
    DataModel::MarginCorrectionParams params;
    params.maxShift = 0.05f;
    const RealGingiva::MarginCorrection correction = scan.correct( params );
    ASSERT_GT( correction.movedRingVertCount, 0 );
    EXPECT_LE( correction.maxRingShift, params.maxShift + cEps );
    for ( const MR::VertId v : scan.rimVerts )
        EXPECT_LE( ( scan.scanMesh.points[v] - pointsBefore[v] ).length(), params.maxShift + cEps ) << v;
}

TEST( SmileInspectorTests_MarginCorrection, RingOfAToothWithoutAMeshStaysWhereItIs )
{
    // half the rim is the ring of a tooth with no mesh, so the other half is an open run with its ends on it
    ScanRoundTooth scan;
    const MR::VertCoords pointsBefore = scan.scanMesh.points;
    DentalContainer<MR::VertBitSet> marginVerts;
    marginVerts[cTooth] = MR::VertBitSet( scan.scanMesh.topology.vertSize() );
    marginVerts[cToothWithoutMesh] = MR::VertBitSet( scan.scanMesh.topology.vertSize() );
    for ( const MR::VertId v : scan.rimVerts )
        marginVerts[pointsBefore[v].x < 0.f ? cTooth : cToothWithoutMesh].set( v );
    const RealGingiva::RingLabels labels = RealGingiva::labelRingVerts( scan.scanMesh.topology, marginVerts );
    const RealGingiva::MarginCorrection correction =
        RealGingiva::correctMargins( scan.scanMesh, labels, scan.toothMeshes, scan.toothXfs, {} );

    EXPECT_GT( correction.movedRingVertCount, 0 );
    EXPECT_LE( correction.movedRingVertCount, marginVerts[cTooth].count() );
    for ( const MR::VertId v : marginVerts[cToothWithoutMesh] )
        EXPECT_EQ( scan.scanMesh.points[v], pointsBefore[v] ) << v;
}
