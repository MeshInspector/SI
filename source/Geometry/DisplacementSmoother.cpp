#include "DisplacementSmoother.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRLaplacian.h"

namespace GeometryUtils
{

DisplacementSmoother::DisplacementSmoother( const MR::MeshTopology& topology, const MR::VertBitSet& region )
  : DisplacementSmoother( std::make_shared<const MR::MeshTopology>( topology ), region )
{}

DisplacementSmoother::DisplacementSmoother(
    std::shared_ptr<const MR::MeshTopology> topology, const MR::VertBitSet& region )
  : topology_( std::move( topology ) )
{
    assert( topology_ );
    // unit weights and no shape of its own: the coordinates do not matter, only the displacement is laid out
    factorize_( region, MR::VertCoords( topology_->vertSize() ), MR::EdgeWeights::Unit );
}

DisplacementSmoother::DisplacementSmoother(
    const MR::MeshTopology& topology, const MR::VertBitSet& region, const MR::VertCoords& restPoints )
  : topology_( std::make_shared<const MR::MeshTopology>( topology ) )
{
    factorize_( region, restPoints, MR::EdgeWeights::Cotan );
}

void DisplacementSmoother::factorize_(
    const MR::VertBitSet& region, const MR::VertCoords& weightingPoints, const MR::EdgeWeights edgeWeights )
{
    laplacian_ = std::make_unique<MR::Laplacian>( *topology_, unusedSolverPoints_ );
    laplacian_->initFromPoints( weightingPoints, region, edgeWeights, MR::VertexMass::Unit, MR::RememberShape::No );
    boundaryVerts_ = laplacian_->region() - laplacian_->freeVerts();
    for ( const MR::VertId v : boundaryVerts_ )
        laplacian_->fixVertex( v, false );
    laplacian_->updateSolver();
}

DisplacementSmoother::~DisplacementSmoother() = default;

void DisplacementSmoother::apply( const MR::VertCoords& referencePoints, MR::VertCoords& points ) const
{
    MR::VertCoords displacement( points.size() );
    for ( const MR::VertId v : boundaryVerts_ )
        displacement[v] = points[v] - referencePoints[v];
    // safe from several threads: with the solver factorized in the constructor, applying only reads it
    laplacian_->applyToVector( displacement );
    MR::BitSetParallelFor(
        laplacian_->freeVerts(), [&]( const MR::VertId v ) { points[v] = referencePoints[v] + displacement[v]; } );
}

} // namespace GeometryUtils
