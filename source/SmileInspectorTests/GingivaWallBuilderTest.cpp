#include "Geometry/GingivaWallBuilder.h"
#include "Geometry/MeshFixingUtils.h"

#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"

#include <gtest/gtest.h>

namespace
{

constexpr float cSphereRadius = 10.f;
constexpr float cBottomLevel = -8.f;
constexpr float cBottomWidening = 1.3f;

// stands in for a gingiva cut at its trimline: the boundary is the equator vertex row of a sphere
MR::Mesh makeOpenCapMesh()
{
    MR::Mesh mesh = MR::makeUVSphere( cSphereRadius, 48, 24 );
    MR::FaceBitSet lowerFaces( mesh.topology.faceSize() );
    for ( const MR::FaceId f : mesh.topology.getValidFaces() )
    {
        MR::Vector3f a, b, c;
        mesh.getTriPoints( f, a, b, c );
        if ( std::min( { a.z, b.z, c.z } ) < -1e-4f )
            lowerFaces.set( f );
    }
    mesh.deleteFaces( lowerFaces );
    mesh.pack();
    return mesh;
}

// `wobble` alternates the widening vertex by vertex, which is how a ragged cut reaches the builder
std::vector<MR::Vector3f> makeBottomRing(
    const MR::Mesh& mesh, const std::vector<MR::VertId>& boundaryVerts, const float wobble = 0.f )
{
    std::vector<MR::Vector3f> bottomRing( boundaryVerts.size() );
    for ( size_t i = 0; i < boundaryVerts.size(); ++i )
    {
        const MR::Vector3f& boundaryPoint = mesh.points[boundaryVerts[i]];
        const float widening = cBottomWidening + ( i % 2 == 0 ? wobble : -wobble );
        bottomRing[i] = MR::Vector3f( boundaryPoint.x * widening, boundaryPoint.y * widening, cBottomLevel );
    }
    return bottomRing;
}

GingivaWallBuilder::WallParams makeWallParams( const int smoothingPasses = 2 )
{
    GingivaWallBuilder::WallParams params;
    params.verticalResolution = 10;
    params.smoothingPasses = smoothingPasses;
    params.ringSmoothing = { .iterations = 6, .factor = 0.5f, .keepVolume = false };
    return params;
}

struct WalledMesh
{
    MR::Mesh mesh;
    GingivaWallBuilder::WallResult wall;
    size_t boundarySize = 0;
};

MR::Expected<WalledMesh> buildWalledMesh( MR::Mesh mesh, const int smoothingPasses = 2, const float wobble = 0.f )
{
    auto maybeBoundaryVerts = GingivaWallBuilder::getSingleBoundaryVertsOrdered( mesh );
    if ( !maybeBoundaryVerts )
        return MR::unexpected( maybeBoundaryVerts.error() );

    const size_t boundarySize = maybeBoundaryVerts->size();
    auto maybeWall = GingivaWallBuilder::appendWallToBottomRing(
        mesh, *maybeBoundaryVerts, makeBottomRing( mesh, *maybeBoundaryVerts, wobble ),
        makeWallParams( smoothingPasses ) );
    if ( !maybeWall )
        return MR::unexpected( maybeWall.error() );

    return WalledMesh{ std::move( mesh ), std::move( *maybeWall ), boundarySize };
}

void expectClosedAndClean( const WalledMesh& walled )
{
    EXPECT_GT( walled.wall.wall.count(), 0u );
    EXPECT_GT( walled.wall.bottom.count(), 0u );
    EXPECT_EQ( walled.wall.bottomBoundary.count(), walled.boundarySize );

    EXPECT_TRUE( walled.mesh.topology.findHoleRepresentiveEdges().empty() );
    EXPECT_GT( walled.mesh.volume(), 0.0 );

    // Every wall ring lands between the trimline and the bottom, and the bottom sits at its level.
    float lowestZ = std::numeric_limits<float>::max();
    for ( const MR::VertId v : walled.mesh.topology.getValidVerts() )
        lowestZ = std::min( lowestZ, walled.mesh.points[v].z );
    EXPECT_NEAR( lowestZ, cBottomLevel, 1e-3f );

    const MR::FaceBitSet selfIntersections = MeshFixingUtils::findSelfIntersections( walled.mesh );
    const MR::FaceBitSet capFaces = walled.mesh.topology.getValidFaces() - walled.wall.wall - walled.wall.bottom;
    EXPECT_EQ( ( selfIntersections & walled.wall.wall ).count(), 0u );
    EXPECT_EQ( ( selfIntersections & walled.wall.bottom ).count(), 0u );
    EXPECT_EQ( ( selfIntersections & capFaces ).count(), 0u );
}

// How far the region sits from a discrete minimal surface: what positionVertsSmoothly minimizes.
double totalLaplacianNorm( const MR::Mesh& mesh, const MR::FaceBitSet& region )
{
    double total = 0.0;
    for ( const MR::VertId v : MR::getInnerVerts( mesh.topology, region ) )
    {
        MR::Vector3d neighbourSum;
        int neighbourCount = 0;
        for ( const MR::EdgeId e : MR::orgRing( mesh.topology, v ) )
        {
            neighbourSum += MR::Vector3d( mesh.points[mesh.topology.dest( e )] );
            ++neighbourCount;
        }
        if ( neighbourCount > 0 )
            total += ( MR::Vector3d( mesh.points[v] ) - neighbourSum / double( neighbourCount ) ).length();
    }
    return total;
}

// Mean distance of the region's inner vertices from the z axis, the axis of the cap.
double meanInnerRadius( const MR::Mesh& mesh, const MR::FaceBitSet& region )
{
    double radiusSum = 0.0;
    size_t vertCount = 0;
    for ( const MR::VertId v : MR::getInnerVerts( mesh.topology, region ) )
    {
        radiusSum += std::hypot( mesh.points[v].x, mesh.points[v].y );
        ++vertCount;
    }
    return vertCount ? radiusSum / double( vertCount ) : 0.0;
}

} // namespace

TEST( SmileInspectorTests_GingivaWallBuilder, GingivaWallBuilderSmoothsTheRaggednessOfTheCut )
{
    // a lofted wall carries the ragged cut down every ring; only the smoothing between the fixed rings takes it out
    constexpr float cRaggedCut = 0.1f;
    const auto lofted = buildWalledMesh( makeOpenCapMesh(), 0, cRaggedCut );
    ASSERT_TRUE( lofted.has_value() );
    EXPECT_TRUE( lofted->mesh.topology.findHoleRepresentiveEdges().empty() );

    const auto smoothed = buildWalledMesh( makeOpenCapMesh(), 4, cRaggedCut );
    ASSERT_TRUE( smoothed.has_value() );
    EXPECT_TRUE( smoothed->mesh.topology.findHoleRepresentiveEdges().empty() );

    EXPECT_LT(
        totalLaplacianNorm( smoothed->mesh, smoothed->wall.wall ),
        totalLaplacianNorm( lofted->mesh, lofted->wall.wall ) );
}

TEST( SmileInspectorTests_GingivaWallBuilder, GingivaWallBuilderClosesTheMesh )
{
    const auto walled = buildWalledMesh( makeOpenCapMesh() );
    EXPECT_EQ( walled.has_value() ? std::string{} : walled.error(), std::string{} );
    ASSERT_TRUE( walled.has_value() );
    expectClosedAndClean( *walled );
}

TEST( SmileInspectorTests_GingivaWallBuilder, GingivaWallBuilderBulgesTheWallAlongTheTopTangents )
{
    // columns leaving the cut horizontally outwards stand further out than the lofted ones
    MR::Mesh curvedMesh = makeOpenCapMesh();
    const auto maybeBoundaryVerts = GingivaWallBuilder::getSingleBoundaryVertsOrdered( curvedMesh );
    ASSERT_TRUE( maybeBoundaryVerts.has_value() );
    const std::vector<MR::VertId>& boundaryVerts = *maybeBoundaryVerts;
    const std::vector<MR::Vector3f> bottomRing = makeBottomRing( curvedMesh, boundaryVerts );

    GingivaWallBuilder::ColumnTangents tangents;
    for ( size_t i = 0; i < boundaryVerts.size(); ++i )
    {
        const MR::Vector3f& boundaryPoint = curvedMesh.points[boundaryVerts[i]];
        const MR::Vector3f chord = bottomRing[i] - boundaryPoint;
        tangents.top.push_back( MR::Vector3f( boundaryPoint.x, boundaryPoint.y, 0.f ).normalized() * chord.length() );
        tangents.bottom.push_back( chord );
    }

    const GingivaWallBuilder::WallParams params = makeWallParams();

    MR::Mesh straightMesh = curvedMesh;
    const auto straightWall =
        GingivaWallBuilder::appendWallToBottomRing( straightMesh, boundaryVerts, bottomRing, params );
    ASSERT_TRUE( straightWall.has_value() );
    const auto curvedWall =
        GingivaWallBuilder::appendWallToBottomRing( curvedMesh, boundaryVerts, bottomRing, params, tangents );
    EXPECT_EQ( curvedWall.has_value() ? std::string{} : curvedWall.error(), std::string{} );
    ASSERT_TRUE( curvedWall.has_value() );

    EXPECT_GT( meanInnerRadius( curvedMesh, curvedWall->wall ), meanInnerRadius( straightMesh, straightWall->wall ) );
    expectClosedAndClean( WalledMesh{ std::move( curvedMesh ), *curvedWall, boundaryVerts.size() } );
}

TEST( SmileInspectorTests_GingivaWallBuilder, GingivaWallBuilderRejectsMismatchedRing )
{
    MR::Mesh mesh = makeOpenCapMesh();
    const auto maybeBoundaryVerts = GingivaWallBuilder::getSingleBoundaryVertsOrdered( mesh );
    ASSERT_TRUE( maybeBoundaryVerts.has_value() );

    auto bottomRing = makeBottomRing( mesh, *maybeBoundaryVerts );
    bottomRing.pop_back();

    const auto maybeWall =
        GingivaWallBuilder::appendWallToBottomRing( mesh, *maybeBoundaryVerts, bottomRing, makeWallParams() );
    EXPECT_FALSE( maybeWall.has_value() );
}

TEST( SmileInspectorTests_GingivaWallBuilder, GingivaWallBuilderRejectsCoincidentBottomPoints )
{
    // a naive flattening of a ragged cut lands two boundary verts on one bottom point
    MR::Mesh mesh = makeOpenCapMesh();
    const auto maybeBoundaryVerts = GingivaWallBuilder::getSingleBoundaryVertsOrdered( mesh );
    ASSERT_TRUE( maybeBoundaryVerts.has_value() );

    auto bottomRing = makeBottomRing( mesh, *maybeBoundaryVerts );
    bottomRing[7] = bottomRing[8];
    const size_t vertCountBefore = mesh.topology.vertSize();

    const auto maybeWall =
        GingivaWallBuilder::appendWallToBottomRing( mesh, *maybeBoundaryVerts, bottomRing, makeWallParams() );
    EXPECT_FALSE( maybeWall.has_value() );
    EXPECT_EQ( mesh.topology.vertSize(), vertCountBefore );
}

TEST( SmileInspectorTests_GingivaWallBuilder, GingivaWallBuilderKeepsColumnsWhenTheBoundaryStartsElsewhere )
{
    // a column paired with the wrong bottom point twists the wall into itself
    MR::Mesh mesh = makeOpenCapMesh();
    auto maybeBoundaryVerts = GingivaWallBuilder::getSingleBoundaryVertsOrdered( mesh );
    ASSERT_TRUE( maybeBoundaryVerts.has_value() );
    std::vector<MR::VertId>& boundaryVerts = *maybeBoundaryVerts;
    std::ranges::rotate( boundaryVerts, boundaryVerts.begin() + 5 );
    const std::vector<MR::Vector3f> bottomRing = makeBottomRing( mesh, boundaryVerts );

    const auto maybeWall =
        GingivaWallBuilder::appendWallToBottomRing( mesh, boundaryVerts, bottomRing, makeWallParams() );
    ASSERT_TRUE( maybeWall.has_value() );
    expectClosedAndClean( WalledMesh{ std::move( mesh ), *maybeWall, boundaryVerts.size() } );
}

TEST( SmileInspectorTests_GingivaWallBuilder, GingivaWallBuilderStandsUnderCoincidentBoundaryVerts )
{
    MR::Mesh mesh = makeOpenCapMesh();
    const auto maybeBoundaryVerts = GingivaWallBuilder::getSingleBoundaryVertsOrdered( mesh );
    ASSERT_TRUE( maybeBoundaryVerts.has_value() );
    const std::vector<MR::VertId>& boundaryVerts = *maybeBoundaryVerts;
    const std::vector<MR::Vector3f> bottomRing = makeBottomRing( mesh, boundaryVerts );
    mesh.points[boundaryVerts[1]] = mesh.points[boundaryVerts[0]];

    const auto maybeWall =
        GingivaWallBuilder::appendWallToBottomRing( mesh, boundaryVerts, bottomRing, makeWallParams() );
    ASSERT_TRUE( maybeWall.has_value() );
    EXPECT_TRUE( mesh.topology.findHoleRepresentiveEdges().empty() );
}
