#include "Geometry/FixSelfIntersections.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMeshCollide.h"

#include <gtest/gtest.h>

namespace
{

MR::Mesh makeSphereWithVertexThrough()
{
    MR::Mesh sphere = MR::makeSphere( { .radius = 1.f, .numMeshVertices = 2000 } );
    const MR::VertId pulledVert = sphere.topology.getValidVerts().find_first();
    sphere.points[pulledVert] *= -1.1f;
    sphere.invalidateCaches();
    return sphere;
}

bool hasSelfIntersections( const MR::Mesh& mesh )
{
    return MR::findSelfCollidingTrianglesBS( mesh ).value().any();
}

} // namespace

TEST( SmileInspectorTests_FixSelfIntersections, RelaxReportsAMeshItLeavesClean )
{
    MR::Mesh sphere = makeSphereWithVertexThrough();
    ASSERT_TRUE( hasSelfIntersections( sphere ) );

    EXPECT_TRUE( FixSelfIntersections::relaxSelfIntersections( sphere, {} ) );
    EXPECT_FALSE( hasSelfIntersections( sphere ) );
}

TEST( SmileInspectorTests_FixSelfIntersections, RelaxReportsTheSelfIntersectionsItLeaves )
{
    // two dense spheres sunk deep into each other: one iteration next to the crossing cannot pull them apart
    MR::Mesh spheres = MR::makeSphere( { .radius = 1.f, .numMeshVertices = 2000 } );
    MR::Mesh shiftedSphere = MR::makeSphere( { .radius = 1.f, .numMeshVertices = 2000 } );
    shiftedSphere.transform( MR::AffineXf3f::translation( MR::Vector3f( 0.5f, 0.f, 0.f ) ) );
    spheres.addMesh( shiftedSphere );
    ASSERT_TRUE( hasSelfIntersections( spheres ) );
    const FixSelfIntersections::RelaxSelfIntersectionsParams params{
        .expandMinCount = 1, .expandMaxCount = 1, .relaxMaxCount = 1, .relaxMaxTimes = 1 };

    EXPECT_FALSE( FixSelfIntersections::relaxSelfIntersections( spheres, params ) );
}

TEST( SmileInspectorTests_FixSelfIntersections, RelaxOfACleanMeshReportsItClean )
{
    MR::Mesh sphere = MR::makeSphere( { .radius = 1.f, .numMeshVertices = 500 } );
    EXPECT_TRUE( FixSelfIntersections::relaxSelfIntersections( sphere, {} ) );
}

TEST( SmileInspectorTests_FixSelfIntersections, CreasesMoveTheRegionOnly )
{
    MR::Mesh cube = MR::makeCube();
    const MR::VertCoords pointsBefore = cube.points;
    MR::VertBitSet positiveXVerts( cube.topology.vertSize() );
    for ( const MR::VertId v : cube.topology.getValidVerts() )
        if ( cube.points[v].x > 0.f )
            positiveXVerts.set( v );
    const FixSelfIntersections::RelaxCreasesParams params{ .angleFromPlanar = 1.f };

    FixSelfIntersections::relaxCreases( &cube, params, &positiveXVerts );

    bool regionMoved = false;
    for ( const MR::VertId v : cube.topology.getValidVerts() )
    {
        if ( positiveXVerts.test( v ) )
            regionMoved = regionMoved || cube.points[v] != pointsBefore[v];
        else
            EXPECT_EQ( cube.points[v], pointsBefore[v] ) << int( v );
    }
    EXPECT_TRUE( regionMoved );
}
