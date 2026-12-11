#include "Geometry/DisplacementSmoother.h"

#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"

#include <gtest/gtest.h>

namespace
{

// the motion a sphere's cap is given on its boundary: a shift that grows towards one side, so it is no rigid move
MR::Vector3f boundaryMotion( const MR::Vector3f& point )
{
    return MR::Vector3f( 0.5f + 0.1f * point.x, 0.2f * point.y, 0.3f );
}

} // namespace

TEST( SmileInspectorTests_DisplacementSmoother, MatchesPositionVertsSmoothlyOverTheDisplacement )
{
    const MR::Mesh mesh = MR::makeUVSphere( 10.f, 48, 24 );
    MR::FaceBitSet capFaces( mesh.topology.faceSize() );
    for ( const MR::FaceId f : mesh.topology.getValidFaces() )
        if ( mesh.triCenter( f ).z > 6.f )
            capFaces.set( f );
    const MR::VertBitSet region = MR::getInnerVerts( mesh.topology, capFaces );
    ASSERT_TRUE( region.any() );
    MR::VertBitSet boundaryVerts = region;
    MR::expand( mesh.topology, boundaryVerts, 1 );
    boundaryVerts -= region;

    MR::VertCoords movedPoints = mesh.points;
    for ( const MR::VertId v : boundaryVerts )
        movedPoints[v] += boundaryMotion( mesh.points[v] );

    MR::VertCoords expectedDisplacement( mesh.points.size() );
    for ( const MR::VertId v : boundaryVerts )
        expectedDisplacement[v] = movedPoints[v] - mesh.points[v];
    MR::positionVertsSmoothlySharpBd( mesh.topology, expectedDisplacement, { .region = &region } );

    const GeometryUtils::DisplacementSmoother smoother( mesh.topology, region );
    // twice: the factorization is kept, and a second apply starts from the points given, not from the first result
    for ( int pass = 0; pass < 2; ++pass )
    {
        MR::VertCoords points = movedPoints;
        smoother.apply( mesh.points, points );
        for ( const MR::VertId v : region )
            EXPECT_NEAR( ( points[v] - mesh.points[v] - expectedDisplacement[v] ).length(), 0.f, 1e-4f );
        for ( const MR::VertId v : boundaryVerts )
            EXPECT_EQ( points[v], movedPoints[v] );
    }
}
