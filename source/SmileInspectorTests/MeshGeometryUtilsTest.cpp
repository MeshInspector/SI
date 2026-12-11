#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/TrimlineUtils.h"

#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRegularGridMesh.h"
#include "MRMesh/MRRingIterator.h"

#include <gtest/gtest.h>

namespace
{

MR::Contour3f makePolygon( const size_t cornerCount, const bool repeatFirstCorner )
{
    MR::Contour3f polygon;
    for ( size_t corner = 0; corner < cornerCount; ++corner )
    {
        const float angle = 2.f * MR::PI_F * float( corner ) / float( cornerCount );
        polygon.emplace_back( 10.f * std::cos( angle ), 10.f * std::sin( angle ), 0.f );
    }
    if ( repeatFirstCorner )
        polygon.push_back( polygon.front() );
    return polygon;
}

float shortestEdge( const MR::Contour3f& contour, const size_t edgeCount )
{
    float shortest = FLT_MAX;
    for ( size_t pointIndex = 0; pointIndex < edgeCount; ++pointIndex )
        shortest =
            std::min( shortest, ( contour[( pointIndex + 1 ) % contour.size()] - contour[pointIndex] ).length() );
    return shortest;
}

MR::Vector3f flatGridPoint( const size_t column, const size_t row )
{
    return MR::Vector3f( float( column ), float( row ), 0.f );
}

MR::EdgeId findEdgeBetween( const MR::MeshTopology& topology, const MR::VertId origin, const MR::VertId destination )
{
    for ( MR::EdgeId e : MR::orgRing( topology, origin ) )
        if ( topology.dest( e ) == destination )
            return e;
    return {};
}

} // namespace

TEST( SmileInspectorTests_MeshGeometryUtils, SmoothedClosedContourRepeatingItsFirstPointStaysClosed )
{
    MR::Contour3f contour = makePolygon( 12, true );
    GeometryUtils::smoothContour( contour, 2, 5 );
    ASSERT_EQ( contour.size(), 13u );
    EXPECT_EQ( contour.front(), contour.back() );
    EXPECT_GT( shortestEdge( contour, 12 ), 1.f );
}

TEST( SmileInspectorTests_MeshGeometryUtils, SmoothedClosedLoopKeepsAllItsVerticesApart )
{
    // a mesh boundary loop: no repeated first point, so the last vertex must not be copied onto the first
    MR::Contour3f contour = makePolygon( 12, false );
    GeometryUtils::smoothContour( contour, 2, 5 );
    ASSERT_EQ( contour.size(), 12u );
    EXPECT_GT( shortestEdge( contour, 12 ), 1.f );
}

TEST( SmileInspectorTests_MeshGeometryUtils, ShrinkFromBoundaryLeavesTheFacesAwayFromTheBoundary )
{
    const auto plate = MR::makeRegularGridMesh( 11, 11, []( size_t, size_t ) { return true; }, flatGridPoint );
    ASSERT_TRUE( plate.has_value() );
    const MR::MeshTopology& topology = plate->topology;
    const MR::FaceBitSet facesAwayFromBoundary = GeometryUtils::shrinkFromBoundary( topology, 2 );
    ASSERT_TRUE( facesAwayFromBoundary.any() );
    EXPECT_LT( facesAwayFromBoundary.count(), topology.numValidFaces() );
    const MR::VertBitSet boundaryVerts =
        MR::getIncidentVerts( topology, GeometryUtils::getFaceOnBoundary( topology, topology.getValidFaces() ) );
    EXPECT_TRUE( ( MR::getIncidentVerts( topology, facesAwayFromBoundary ) & boundaryVerts ).none() );
}

TEST(
    SmileInspectorTests_MeshGeometryUtils, SmoothedOnMeshClosedContourStaysClosedWhenItsEndsAreWrittenByOppositeEdges )
{
    const auto plate = MR::makeRegularGridMesh( 11, 11, []( size_t, size_t ) { return true; }, flatGridPoint );
    ASSERT_TRUE( plate.has_value() );
    const MR::MeshTopology& topology = plate->topology;
    const MR::EdgeId seamEdge = findEdgeBetween( topology, MR::VertId( 5 * 11 ), MR::VertId( 5 * 11 + 1 ) );
    ASSERT_TRUE( seamEdge.valid() );

    // these two spellings of one point differ in the last bit of x
    const MR::MeshTriPoint seamStart( MR::MeshEdgePoint( seamEdge.sym(), 0.9f ) );
    const MR::MeshTriPoint seamEnd( MR::MeshEdgePoint( seamEdge, 0.1f ) );
    ASSERT_TRUE( MR::same( topology, seamStart, seamEnd ) );
    ASSERT_NE( plate->triPoint( seamStart ), plate->triPoint( seamEnd ) );

    std::vector<MR::MeshTriPoint> contour{ seamStart };
    const size_t pointCount = 24;
    for ( size_t pointIndex = 1; pointIndex < pointCount; ++pointIndex )
    {
        const float angle = MR::PI_F + 2.f * MR::PI_F * float( pointIndex ) / float( pointCount );
        const MR::Vector3f circlePoint( 5.f + 4.9f * std::cos( angle ), 5.f + 4.9f * std::sin( angle ), 0.f );
        contour.push_back( MR::findProjection( circlePoint, *plate ).mtp( plate->topology ) );
    }
    contour.push_back( seamEnd );

    GeometryUtils::SmoothContourOnMeshParams params;
    params.smoothSteps = 5;
    ASSERT_TRUE( GeometryUtils::smoothContourOnMesh( *plate, contour, params ) );
    EXPECT_TRUE( MR::same( topology, contour.front(), contour.back() ) );
}

TEST( SmileInspectorTests_MeshGeometryUtils, FindVertsCloseToKeepsTheCandidatesNearAnySourceVertex )
{
    const auto sourcePlate = MR::makeRegularGridMesh( 11, 11, []( size_t, size_t ) { return true; }, flatGridPoint );
    const auto candidatePlate = MR::makeRegularGridMesh(
        21, 21, []( size_t, size_t ) { return true; },
        []( size_t column, size_t row ) { return MR::Vector3f( 0.5f * float( column ), 0.5f * float( row ), 0.2f ); } );
    ASSERT_TRUE( sourcePlate.has_value() && candidatePlate.has_value() );
    MR::VertBitSet sourceVerts( sourcePlate->topology.vertSize() );
    for ( size_t vertIndex = 0; vertIndex < sourceVerts.size(); vertIndex += 3 )
        sourceVerts.set( MR::VertId( vertIndex ) );
    const float maxDistance = 0.75f;

    MR::VertBitSet expectedCloseVerts( candidatePlate->topology.vertSize() );
    for ( const MR::VertId candidate : candidatePlate->topology.getValidVerts() )
        for ( const MR::VertId source : sourceVerts )
            if ( ( candidatePlate->points[candidate] - sourcePlate->points[source] ).lengthSq() <
                 maxDistance * maxDistance )
                expectedCloseVerts.set( candidate );
    ASSERT_TRUE( expectedCloseVerts.any() );
    ASSERT_LT( expectedCloseVerts.count(), candidatePlate->topology.numValidVerts() );

    EXPECT_EQ(
        GeometryUtils::findVertsCloseTo(
            candidatePlate->points, candidatePlate->topology.getValidVerts(), sourcePlate->points, sourceVerts,
            maxDistance ),
        expectedCloseVerts );
    EXPECT_TRUE(
        GeometryUtils::findVertsCloseTo(
            candidatePlate->points, candidatePlate->topology.getValidVerts(), sourcePlate->points,
            MR::VertBitSet( sourcePlate->topology.vertSize() ), maxDistance )
            .none() );
}

TEST( SmileInspectorTests_TrimlineUtils, ShortestEdgePathGoesThroughTheVertexNearestToEachKeyPoint )
{
    const auto plate = MR::makeRegularGridMesh( 11, 11, []( size_t, size_t ) { return true; }, flatGridPoint );
    ASSERT_TRUE( plate.has_value() );
    const MR::MeshTopology& topology = plate->topology;
    const MR::VertId firstNearest( 1 * 11 + 2 );
    const MR::VertId lastNearest( 8 * 11 + 8 );
    const MR::EdgeId firstEdge = findEdgeBetween( topology, MR::VertId( 1 * 11 + 1 ), firstNearest );
    const MR::EdgeId lastEdge = findEdgeBetween( topology, MR::VertId( 8 * 11 + 7 ), lastNearest );
    ASSERT_TRUE( firstEdge.valid() && lastEdge.valid() );

    // both key points lie next to the destination of their edge, not its origin
    const std::vector<MR::MeshTriPoint> keyPoints{
        MR::MeshTriPoint( MR::MeshEdgePoint( firstEdge, 0.9f ) ),
        MR::MeshTriPoint( MR::MeshEdgePoint( lastEdge, 0.9f ) ) };
    const MR::EdgeLoop path = TrimlineUtils::getShortestEdgePath( *plate, keyPoints, FLT_MAX, false );
    ASSERT_FALSE( path.empty() );
    EXPECT_EQ( topology.org( path.front() ), firstNearest );
    EXPECT_EQ( topology.dest( path.back() ), lastNearest );
}
