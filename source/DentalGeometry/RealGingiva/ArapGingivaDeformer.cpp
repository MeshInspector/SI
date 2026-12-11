#include "ArapGingivaDeformer.h"

#include "CrownPatches.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRPointToPointAligningTransform.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"

namespace
{

constexpr float cMinEdgeWeight = 0.01f;
constexpr float cMaxEdgeWeight = 10.f;
const MR::Matrix3f cIdentityRotation;

MR::Matrix3f fitOneRingRotation(
    const MR::MeshTopology& topology, const MR::VertCoords& restPoints, const MR::VertCoords& points,
    const MR::UndirectedEdgeScalars& edgeWeights, const MR::VertId v )
{
    MR::PointToPointAligningTransform aligning;
    bool anyEdge = false;
    for ( const MR::EdgeId e : MR::orgRing( topology, v ) )
    {
        const float weight = edgeWeights[e.undirected()];
        if ( !( weight > 0.f ) )
            continue;
        const MR::VertId neighbour = topology.dest( e );
        const MR::Vector3f restEdge = restPoints[neighbour] - restPoints[v];
        const MR::Vector3f edge = points[neighbour] - points[v];
        // each edge with its opposite: the centroid stays at the vertex, so only the turn of the edges is fitted
        aligning.add( restEdge, edge, weight );
        aligning.add( -restEdge, -edge, weight );
        anyEdge = true;
    }
    return anyEdge ? MR::Matrix3f( aligning.findBestRigidXf().A ) : cIdentityRotation;
}

} // namespace

namespace RealGingiva
{

MR::Expected<void> ArapGingivaDeformer::prepareSurface_(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
    const std::vector<MarginRing>& rings )
{
    const MR::MeshTopology& topology = zeroStageMesh.topology;
    const SurfaceSolveSetup solveSetup = setUpSurfaceSolve_( zeroStageMesh, markup, basis, rings );
    if ( auto prepared = ringBlending_.prepare( zeroStageMesh.points, rings, solveSetup ); !prepared )
        return prepared;
    const SurfaceSolveVerts& solveVerts = solveSetup.verts;

    // the global step solves the scan alone: the wall stays at the zero stage until the follower moves it
    const MR::MeshTopology scanOnlyTopology =
        solveSetup.region.throughWall ? makeSurfaceSolveTopology( topology, markup, false ) : MR::MeshTopology{};
    const MR::MeshTopology& scanTopology = solveSetup.region.throughWall ? scanOnlyTopology : solveSetup.topology;
    MR::VertBitSet freeVerts = dropUnheldPieces( scanTopology, ringBlending_.blendedVerts() - solveVerts.ringVerts );
    if ( freeVerts.none() )
        return MR::unexpected( "Nothing between the margin rings and the anchors for ARAP to solve" );
    // before the patches are taken out below: the untangling may still free them
    surfaceHeldVerts_ = solveVerts.deformableVerts - freeVerts;
    // laid out anew over their moved rings right after, the patches under the crowns are not worth solving
    if ( params_.relayUnderTooth )
        freeVerts -= MR::getInnerVerts( topology, unionOfPatches( markup.underTooth ) );
    MR::VertBitSet rotatedVerts = freeVerts;
    MR::expand( topology, rotatedVerts, 1 );
    rotatedVerts &= ringBlending_.blendedVerts();
    freeVertList_.assign( begin( freeVerts ), end( freeVerts ) );
    rotatedVertList_.assign( begin( rotatedVerts ), end( rotatedVerts ) );
    rotatedVertIndices_.clear();
    rotatedVertIndices_.resize( topology.vertSize(), -1 );
    MR::fillVectorWithSeqNums( rotatedVerts, rotatedVertIndices_ );

    // only the edges of the zone's own faces: an edge of the wall alone would tie the cut to where the wall was
    const MR::UndirectedEdgeBitSet deformableEdges = MR::getIncidentEdges( topology, markup.deformable );
    edgeWeights_.clear();
    edgeWeights_.resize( topology.undirectedEdgeSize(), 0.f );
    MR::BitSetParallelFor(
        deformableEdges, [&]( const MR::UndirectedEdgeId ue )
        { edgeWeights_[ue] = std::clamp( zeroStageMesh.cotan( ue ), cMinEdgeWeight, cMaxEdgeWeight ); } );
    return globalStep_.prepare( scanTopology, freeVerts, edgeWeights_ );
}

MR::Expected<void> ArapGingivaDeformer::deformSurfacePoints_(
    const DataModel::GingivaDeformerInput& input, const std::vector<RingMotion>& motions, MR::VertCoords& points ) const
{
    // the ring blending seeds the solve and settles the rings, which the global step then holds
    ringBlending_.apply( input.zeroStageMesh.points, motions, points );

    std::vector<MR::Matrix3f> rotations( rotatedVertList_.size() );
    std::vector<MR::Vector3f> rotatedRestEdgeSums( freeVertList_.size() );
    for ( int round = 0; round < std::max( 1, params_.arapRounds ); ++round )
    {
        fitRotations_( input.zeroStageMesh, points, rotations );
        sumRotatedRestEdges_( input.zeroStageMesh, rotations, rotatedRestEdgeSums );
        globalStep_.solve( rotatedRestEdgeSums, points );
    }
    return {};
}

void ArapGingivaDeformer::fitRotations_(
    const MR::Mesh& zeroStageMesh, const MR::VertCoords& points, std::vector<MR::Matrix3f>& rotations ) const
{
    MR::ParallelFor(
        rotatedVertList_,
        [&]( const size_t listIndex )
        {
            rotations[listIndex] = fitOneRingRotation(
                zeroStageMesh.topology, zeroStageMesh.points, points, edgeWeights_, rotatedVertList_[listIndex] );
        } );
}

void ArapGingivaDeformer::sumRotatedRestEdges_(
    const MR::Mesh& zeroStageMesh, const std::vector<MR::Matrix3f>& rotations,
    std::vector<MR::Vector3f>& rotatedRestEdgeSums ) const
{
    MR::ParallelFor(
        freeVertList_,
        [&]( const size_t listIndex )
        {
            rotatedRestEdgeSums[listIndex] = rotatedRestEdgeSum_( zeroStageMesh, rotations, freeVertList_[listIndex] );
        } );
}

MR::Vector3f ArapGingivaDeformer::rotatedRestEdgeSum_(
    const MR::Mesh& zeroStageMesh, const std::vector<MR::Matrix3f>& rotations, const MR::VertId v ) const
{
    const MR::MeshTopology& topology = zeroStageMesh.topology;
    const MR::VertCoords& restPoints = zeroStageMesh.points;
    MR::Vector3f weightedSum;
    for ( const MR::EdgeId e : MR::orgRing( topology, v ) )
    {
        const float weight = edgeWeights_[e.undirected()];
        if ( !( weight > 0.f ) )
            continue;
        const MR::VertId neighbour = topology.dest( e );
        const MR::Matrix3f edgeRotation = 0.5f * ( rotationOf_( rotations, v ) + rotationOf_( rotations, neighbour ) );
        weightedSum += weight * ( edgeRotation * ( restPoints[v] - restPoints[neighbour] ) );
    }
    return weightedSum;
}

const MR::Matrix3f& ArapGingivaDeformer::rotationOf_(
    const std::vector<MR::Matrix3f>& rotations, const MR::VertId v ) const
{
    const int listIndex = rotatedVertIndices_[v];
    return listIndex >= 0 ? rotations[size_t( listIndex )] : cIdentityRotation;
}

} // namespace RealGingiva
