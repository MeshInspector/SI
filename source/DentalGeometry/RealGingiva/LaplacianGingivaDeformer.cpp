#include "LaplacianGingivaDeformer.h"

#include "SurfaceSolve.h"

#include "MRMesh/MRLaplacian.h"

namespace RealGingiva
{

LaplacianGingivaDeformer::LaplacianGingivaDeformer( const DeformerParams& params ) : GingivaDeformerBase( params )
{}

LaplacianGingivaDeformer::~LaplacianGingivaDeformer() = default;

MR::Expected<void> LaplacianGingivaDeformer::prepareSurface_(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
    const std::vector<MarginRing>& rings )
{
    SurfaceSolveSetup solveSetup = setUpSurfaceSolve_( zeroStageMesh, markup, basis, rings );
    surfaceTopology_ = std::move( solveSetup.topology );
    const MR::VertBitSet freeVerts = dropUnheldPieces( surfaceTopology_, solveSetup.region.freeVerts );
    if ( freeVerts.none() )
        return MR::unexpected( "The deformable region has no interior to solve for" );
    surfaceHeldVerts_ = solveSetup.verts.deformableVerts - freeVerts;
    laplacian_ = std::make_unique<MR::Laplacian>( surfaceTopology_, unusedSolverPoints_ );
    laplacian_->initFromPoints( zeroStageMesh.points, freeVerts, MR::EdgeWeights::Cotan, MR::VertexMass::NeiArea );
    laplacian_->updateSolver();
    return {};
}

MR::Expected<void> LaplacianGingivaDeformer::deformSurfacePoints_(
    const DataModel::GingivaDeformerInput& input, const std::vector<RingMotion>& motions, MR::VertCoords& points ) const
{
    placeMovingRings( motions, input.zeroStageMesh.points, points );
    // safe from several threads: with the solver factorized in prepare, applying only reads it
    laplacian_->applyToVector( points );
    return {};
}

} // namespace RealGingiva
