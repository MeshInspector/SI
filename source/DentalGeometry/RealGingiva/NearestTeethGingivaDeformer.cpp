#include "NearestTeethGingivaDeformer.h"

namespace RealGingiva
{

MR::Expected<void> NearestTeethGingivaDeformer::prepareSurface_(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
    const std::vector<MarginRing>& rings )
{
    const SurfaceSolveSetup solveSetup = setUpSurfaceSolve_( zeroStageMesh, markup, basis, rings );
    if ( auto prepared = ringBlending_.prepare( zeroStageMesh.points, rings, solveSetup ); !prepared )
        return prepared;
    surfaceHeldVerts_ = solveSetup.verts.deformableVerts - ringBlending_.blendedVerts();
    return {};
}

MR::Expected<void> NearestTeethGingivaDeformer::deformSurfacePoints_(
    const DataModel::GingivaDeformerInput& input, const std::vector<RingMotion>& motions, MR::VertCoords& points ) const
{
    ringBlending_.apply( input.zeroStageMesh.points, motions, points );
    return {};
}

} // namespace RealGingiva
