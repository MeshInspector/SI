#include "SurfaceSolve.h"

#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRRegionBoundary.h"

namespace RealGingiva
{

namespace
{

MR::VertBitSet collectFreeVertsThroughWall(
    const MR::MeshTopology& topology, const DataModel::RealGingivaMarkup& markup, const SurfaceSolveVerts& solveVerts )
{
    return ( solveVerts.deformableVerts | MR::getIncidentVerts( topology, markup.exportRegions.wall ) ) -
        MR::getIncidentVerts( topology, markup.exportRegions.bottom ) - solveVerts.ringVerts - solveVerts.distalAnchors;
}

MR::VertBitSet collectFreeScanVerts( const MR::MeshTopology& topology, const SurfaceSolveVerts& solveVerts )
{
    const MR::VertBitSet freeVerts = solveVerts.deformableVerts - solveVerts.ringVerts;
    if ( solveVerts.distalAnchors.any() )
        return freeVerts - solveVerts.distalAnchors;

    Logs::warn( "Real gingiva: no gingiva behind the last molars, holding the whole rim" );
    MR::VertBitSet innerDeformableVerts = solveVerts.deformableVerts;
    MR::shrink( topology, innerDeformableVerts, 1 );
    return freeVerts & innerDeformableVerts;
}

SurfaceSolveVerts collectSurfaceSolveVerts(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
    const std::vector<MarginRing>& rings, const float distalAnchorOffset )
{
    SurfaceSolveVerts solveVerts;
    solveVerts.deformableVerts = MR::getIncidentVerts( zeroStageMesh.topology, markup.deformable );
    solveVerts.ringVerts = collectRingVerts( zeroStageMesh.topology, rings );
    solveVerts.distalAnchors =
        collectDistalAnchorVerts( zeroStageMesh, solveVerts.deformableVerts, basis, rings, distalAnchorOffset );
    return solveVerts;
}

SurfaceSolveRegion selectSurfaceSolveRegion(
    const MR::MeshTopology& topology, const DataModel::RealGingivaMarkup& markup, const SurfaceSolveVerts& solveVerts,
    const bool cutLineFollowsTeeth )
{
    SurfaceSolveRegion solveRegion;
    solveRegion.throughWall = cutLineFollowsTeeth && markup.exportRegions.bottom.any();
    solveRegion.freeVerts = solveRegion.throughWall ? collectFreeVertsThroughWall( topology, markup, solveVerts )
                                                    : collectFreeScanVerts( topology, solveVerts );
    return solveRegion;
}

} // namespace

SurfaceSolveSetup setUpSurfaceSolve(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
    const std::vector<MarginRing>& rings, const float distalAnchorOffset, const bool cutLineFollowsTeeth )
{
    SurfaceSolveSetup setup;
    setup.verts = collectSurfaceSolveVerts( zeroStageMesh, markup, basis, rings, distalAnchorOffset );
    setup.region = selectSurfaceSolveRegion( zeroStageMesh.topology, markup, setup.verts, cutLineFollowsTeeth );
    setup.topology = makeSurfaceSolveTopology( zeroStageMesh.topology, markup, setup.region.throughWall );
    return setup;
}

MR::MeshTopology makeSurfaceSolveTopology(
    const MR::MeshTopology& zeroStageTopology, const DataModel::RealGingivaMarkup& markup, const bool throughWall )
{
    MR::MeshTopology solveTopology = zeroStageTopology;
    // left out of the solve, the wall stays at the zero stage until the follower moves it and holds the trimline back
    solveTopology.deleteFaces(
        throughWall ? markup.exportRegions.bottom : markup.exportRegions.wall | markup.exportRegions.bottom );
    return solveTopology;
}

MR::VertBitSet dropUnheldPieces( const MR::MeshTopology& topology, const MR::VertBitSet& freeVerts )
{
    const MR::VertBitSet heldVerts = topology.getValidVerts() - freeVerts;
    const MR::FaceBitSet heldPieces =
        MR::MeshComponents::getComponents( topology, MR::getIncidentFaces( topology, heldVerts ) );
    MR::VertBitSet heldFreeVerts = freeVerts & MR::getIncidentVerts( topology, heldPieces );
    if ( const size_t droppedVertCount = ( freeVerts - heldFreeVerts ).count() )
        Logs::warn( "Real gingiva: {} vertices lie on pieces nothing holds and stay as built", droppedVertCount );
    return heldFreeVerts;
}

void placeMovingRings(
    const std::vector<RingMotion>& motions, const MR::VertCoords& zeroStagePoints, MR::VertCoords& points )
{
    for ( const RingMotion& motion : motions )
        if ( motion.moves )
            for ( const MR::VertId v : motion.ring->verts )
                points[v] = motion.apply( zeroStagePoints[v] );
}

} // namespace RealGingiva
