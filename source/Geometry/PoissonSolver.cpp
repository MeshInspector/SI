#include "PoissonSolver.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRMeshTopology.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRRingIterator.h"
#include "MRMesh/MRVector.h"
#include "MRPch/MREigen.h"

#include <Eigen/SparseCholesky>

namespace GeometryUtils
{

struct PoissonSolver::Factorization
{
    Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>> solver;
};

PoissonSolver::PoissonSolver() = default;

PoissonSolver::~PoissonSolver() = default;

MR::Expected<void> PoissonSolver::prepare(
    const MR::MeshTopology& topology, const MR::VertBitSet& freeVerts, const MR::UndirectedEdgeScalars& edgeWeights )
{
    factorization_.reset();
    freeVertList_.assign( begin( freeVerts ), end( freeVerts ) );
    heldNeighbourEdges_.clear();
    MR::Vector<int, MR::VertId> freeVertIndices( topology.vertSize(), -1 );
    MR::fillVectorWithSeqNums( freeVerts, freeVertIndices );

    std::vector<Eigen::Triplet<double>> matrixEntries;
    for ( int freeIndex = 0; freeIndex < int( freeVertList_.size() ); ++freeIndex )
    {
        double weightSum = 0.;
        for ( const MR::EdgeId e : MR::orgRing( topology, freeVertList_[freeIndex] ) )
        {
            const float weight = edgeWeights[e.undirected()];
            const MR::VertId neighbour = topology.dest( e );
            weightSum += weight;
            if ( freeVertIndices[neighbour] >= 0 )
                matrixEntries.emplace_back( freeIndex, freeVertIndices[neighbour], -weight );
            else
                heldNeighbourEdges_.push_back( { freeIndex, neighbour, weight } );
        }
        if ( !( weightSum > 0. ) )
            return MR::unexpected( "A free vertex has no weighted edge to be solved by" );
        matrixEntries.emplace_back( freeIndex, freeIndex, weightSum );
    }

    const int freeCount = int( freeVertList_.size() );
    if ( freeCount == 0 )
        return MR::unexpected( "No free vertices to solve" );
    Eigen::SparseMatrix<double> matrix( freeCount, freeCount );
    matrix.setFromTriplets( matrixEntries.begin(), matrixEntries.end() );
    auto factorization = std::make_unique<Factorization>();
    factorization->solver.compute( matrix );
    // a piece nothing holds leaves a pivot of round-off size rather than an exact zero, which info() alone would miss
    const double largestWeightSum = matrix.diagonal().maxCoeff();
    if ( factorization->solver.info() != Eigen::Success ||
         ( factorization->solver.vectorD().array() <= 1e-12 * largestWeightSum ).any() )
        return MR::unexpected(
            "The laplacian of the free vertices is singular: some piece of them is held by nothing" );
    factorization_ = std::move( factorization );
    return {};
}

void PoissonSolver::solve( const std::vector<MR::Vector3f>& rightHandSides, MR::VertCoords& points ) const
{
    assert( factorization_ && rightHandSides.size() == freeVertList_.size() );
    std::array<Eigen::VectorXd, 3> coordinateRightHandSides;
    for ( int coordinate = 0; coordinate < 3; ++coordinate )
    {
        Eigen::VectorXd& coordinateRightHandSide = coordinateRightHandSides[coordinate];
        coordinateRightHandSide.resize( Eigen::Index( freeVertList_.size() ) );
        for ( size_t freeIndex = 0; freeIndex < freeVertList_.size(); ++freeIndex )
            coordinateRightHandSide( Eigen::Index( freeIndex ) ) = rightHandSides[freeIndex][coordinate];
        for ( const HeldNeighbourEdge& heldEdge : heldNeighbourEdges_ )
            coordinateRightHandSide( heldEdge.freeIndex ) +=
                double( heldEdge.weight ) * points[heldEdge.heldVert][coordinate];
    }

    // the substitutions only read the factorization, so the coordinates go side by side
    std::array<Eigen::VectorXd, 3> coordinateSolutions;
    MR::ParallelFor(
        0, 3, [&]( const int coordinate )
        { coordinateSolutions[coordinate] = factorization_->solver.solve( coordinateRightHandSides[coordinate] ); } );
    MR::ParallelFor(
        freeVertList_,
        [&]( const size_t freeIndex )
        {
            const Eigen::Index row = Eigen::Index( freeIndex );
            points[freeVertList_[freeIndex]] = MR::Vector3f(
                float( coordinateSolutions[0]( row ) ), float( coordinateSolutions[1]( row ) ),
                float( coordinateSolutions[2]( row ) ) );
        } );
}

} // namespace GeometryUtils
