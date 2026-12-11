#include "Geometry/PoissonSolver.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRegularGridMesh.h"
#include "MRMesh/MRRingIterator.h"

#include <gtest/gtest.h>

namespace
{

MR::Vector3f wavyPlatePoint( const size_t column, const size_t row )
{
    const float x = 0.5f * float( column );
    const float y = 0.5f * float( row );
    return MR::Vector3f( x, y, std::sin( x ) * std::cos( 0.7f * y ) );
}

} // namespace

TEST( SmileInspectorTests_PoissonSolver, RestoresTheShapeItsLaplacianWasTakenFrom )
{
    const MR::Mesh plate = *MR::makeRegularGridMesh( 21, 21, []( size_t, size_t ) { return true; }, wavyPlatePoint );
    const MR::MeshTopology& topology = plate.topology;
    const MR::VertBitSet freeVerts = topology.getValidVerts() - topology.findBdVerts();
    MR::UndirectedEdgeScalars edgeWeights( topology.undirectedEdgeSize() );
    for ( MR::UndirectedEdgeId ue( 0 ); ue < edgeWeights.size(); ++ue )
        edgeWeights[ue] = 1.f + 0.1f * float( int( ue ) % 7 );

    GeometryUtils::PoissonSolver solver;
    ASSERT_TRUE( solver.prepare( topology, freeVerts, edgeWeights ).has_value() );
    // the right-hand side is the weighted laplacian of the plate itself, so the solve has to give the plate back
    std::vector<MR::Vector3f> rightHandSides;
    for ( const MR::VertId v : freeVerts )
    {
        MR::Vector3f weightedEdgeSum;
        for ( const MR::EdgeId e : MR::orgRing( topology, v ) )
            weightedEdgeSum += edgeWeights[e.undirected()] * ( plate.points[v] - plate.points[topology.dest( e )] );
        rightHandSides.push_back( weightedEdgeSum );
    }
    MR::VertCoords points = plate.points;
    for ( const MR::VertId v : freeVerts )
        points[v] = MR::Vector3f();
    solver.solve( rightHandSides, points );
    for ( const MR::VertId v : topology.getValidVerts() )
        EXPECT_NEAR( ( points[v] - plate.points[v] ).length(), 0.f, 1e-4f );
}

TEST( SmileInspectorTests_PoissonSolver, RefusesAPieceNothingHolds )
{
    const MR::Mesh plate = *MR::makeRegularGridMesh( 5, 5, []( size_t, size_t ) { return true; }, wavyPlatePoint );
    const MR::UndirectedEdgeScalars edgeWeights( plate.topology.undirectedEdgeSize(), 1.f );
    GeometryUtils::PoissonSolver solver;
    EXPECT_FALSE( solver.prepare( plate.topology, plate.topology.getValidVerts(), edgeWeights ).has_value() );
}
