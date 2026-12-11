#include "Geometry/PartialOffsetHealing.h"

#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRRegionBoundary.h"

#include <gtest/gtest.h>

namespace
{

// two spheres overlapping by half their radius, in one mesh: a circle of self-intersections where they cross
MR::Mesh makeTwoCrossingSpheres()
{
    MR::Mesh spheres = MR::makeSphere( { .radius = 1.f, .numMeshVertices = 4000 } );
    MR::Mesh shiftedSphere = spheres;
    shiftedSphere.transform( MR::AffineXf3f::translation( MR::Vector3f( 1.5f, 0.f, 0.f ) ) );
    spheres.addMesh( shiftedSphere );
    return spheres;
}

} // namespace

TEST( SmileInspectorTests_PartialOffsetHealing, CoverSwallowsTheCirclesWhereTwoSpheresCross )
{
    const MR::Mesh spheres = makeTwoCrossingSpheres();
    const auto selfCollidingFaces = MR::findSelfCollidingTrianglesBS( spheres );
    ASSERT_TRUE( selfCollidingFaces.has_value() );
    ASSERT_TRUE( selfCollidingFaces->any() );

    const auto healed = PartialOffsetHealing::healByPartialOffset(
        spheres, *selfCollidingFaces, { .voxelSize = 0.02f, .offset = 0.05f, .expandHops = 2 } );
    ASSERT_TRUE( healed.has_value() ) << healed.error();

    const auto selfCollidingAfter = MR::findSelfCollidingTrianglesBS( healed->mesh );
    ASSERT_TRUE( selfCollidingAfter.has_value() );
    EXPECT_TRUE( selfCollidingAfter->none() );
    // regions are counted by topology, and the circle leaves a band on each sphere
    EXPECT_EQ( healed->coveredRegionCount, 2 );
    EXPECT_TRUE( healed->coverFaces.any() );
    for ( const MR::FaceId f : healed->mesh.topology.getValidFaces() )
        EXPECT_TRUE( spheres.topology.hasFace( healed->newToOldFaces[f] ) ) << "face " << int( f ) << " maps to none";
}

TEST( SmileInspectorTests_PartialOffsetHealing, RegionTouchingKeptVertsIsLeft )
{
    const MR::Mesh spheres = makeTwoCrossingSpheres();
    const auto selfCollidingFaces = MR::findSelfCollidingTrianglesBS( spheres );
    ASSERT_TRUE( selfCollidingFaces.has_value() );

    const MR::VertBitSet keptVerts = MR::getIncidentVerts( spheres.topology, *selfCollidingFaces );
    const auto healed = PartialOffsetHealing::healByPartialOffset( spheres, *selfCollidingFaces, {}, &keptVerts );
    EXPECT_FALSE( healed.has_value() );
}
