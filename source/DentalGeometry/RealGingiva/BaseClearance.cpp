#include "BaseClearance.h"

#include "CrownPatches.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshMath.h"
#include "MRMesh/MRMeshTopology.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"

namespace
{

// a lift this much past the one a sink starts with is relaxed in full, so a sink growing from nothing changes little
constexpr float cFullyRelaxedExtraLift = 0.1f; // mm

MR::VertBitSet findSunkVerts(
    const MR::Plane3f& basePlane, const MR::VertBitSet& movableVerts, const MR::VertCoords& points,
    const float tolerance )
{
    MR::VertBitSet sunkVerts( movableVerts.size() );
    MR::BitSetParallelFor(
        movableVerts,
        [&]( const MR::VertId v )
        {
            if ( basePlane.distance( points[v] ) < -tolerance )
                sunkVerts.set( v );
        } );
    return sunkVerts;
}

float findDeepestBelow( const MR::Plane3f& basePlane, const MR::VertBitSet& sunkVerts, const MR::VertCoords& points )
{
    float deepestBelow = 0.f;
    for ( const MR::VertId v : sunkVerts )
        deepestBelow = std::max( deepestBelow, -basePlane.distance( points[v] ) );
    return deepestBelow;
}

struct BaseLift
{
    MR::VertBitSet liftedVerts;
    MR::VertCoords lifts;
};

// a lift faded harmonically from the sunk vertices only rises, so no crease forms round the flat patch
BaseLift liftAndSpread(
    const MR::MeshTopology& topology, const MR::VertCoords& zeroStagePoints, const MR::Plane3f& liftPlane,
    const MR::VertBitSet& sunkVerts, const MR::VertBitSet& movableVerts, const float spreadRadius,
    MR::VertCoords& points )
{
    BaseLift baseLift{ sunkVerts, MR::VertCoords( points.size() ) };
    for ( const MR::VertId v : sunkVerts )
        baseLift.lifts[v] = -liftPlane.n * liftPlane.distance( points[v] );
    // measured as scanned: the edges a deep sink stretched would use the radius up before reaching a neighbour
    if ( spreadRadius > 0.f )
        MR::dilateRegion( topology, zeroStagePoints, baseLift.liftedVerts, spreadRadius );
    baseLift.liftedVerts &= movableVerts;
    const MR::VertBitSet followingVerts = baseLift.liftedVerts - sunkVerts;
    if ( followingVerts.any() )
        MR::positionVertsSmoothlySharpBd(
            topology, baseLift.lifts, MR::PositionVertsSmoothlyParams{ .region = &followingVerts } );
    MR::BitSetParallelFor( baseLift.liftedVerts, [&]( const MR::VertId v ) { points[v] += baseLift.lifts[v]; } );
    return baseLift;
}

// one share per connected lift, set by its deepest vertex, so neighbours that sank unevenly relax alike
MR::Vector<float, MR::VertId> findRelaxShares(
    const MR::MeshTopology& topology, const BaseLift& baseLift, const MR::VertBitSet& sunkVerts,
    const float smallestLift )
{
    MR::UnionFind<MR::VertId> liftComponents =
        MR::MeshComponents::getUnionFindStructureVerts( topology, &baseLift.liftedVerts );
    const MR::Vector<MR::VertId, MR::VertId>& liftRoots = liftComponents.roots();
    MR::Vector<float, MR::VertId> deepestLifts( baseLift.lifts.size(), 0.f );
    for ( const MR::VertId v : sunkVerts )
        deepestLifts[liftRoots[v]] = std::max( deepestLifts[liftRoots[v]], baseLift.lifts[v].length() );
    MR::Vector<float, MR::VertId> relaxShares( baseLift.lifts.size(), 0.f );
    for ( const MR::VertId v : baseLift.liftedVerts )
        relaxShares[v] = std::clamp( ( deepestLifts[liftRoots[v]] - smallestLift ) / cFullyRelaxedExtraLift, 0.f, 1.f );
    return relaxShares;
}

void relaxByLift(
    const MR::MeshTopology& topology, const BaseLift& baseLift, const MR::VertBitSet& sunkVerts,
    const MR::VertBitSet& sharpVerts, const float smallestLift, const int relaxIterations, MR::VertCoords& points )
{
    const MR::VertBitSet relaxedVerts = baseLift.liftedVerts - sharpVerts;
    const MR::Vector<float, MR::VertId> relaxShares = findRelaxShares( topology, baseLift, sunkVerts, smallestLift );
    const MR::VertCoords liftedPoints = points;
    // relaxing moves a vertex to an average of its neighbours, all of them at or above the base by now
    RealGingiva::smoothRegion( topology, points, relaxedVerts, false, relaxIterations );
    MR::BitSetParallelFor(
        relaxedVerts,
        [&]( const MR::VertId v ) { points[v] = liftedPoints[v] + ( points[v] - liftedPoints[v] ) * relaxShares[v]; } );
}

int countTurnedFaces(
    const MR::MeshTopology& topology, const MR::VertCoords& pointsBefore, const MR::VertCoords& points,
    const MR::VertBitSet& liftedVerts )
{
    int turnedFaceCount = 0;
    for ( const MR::FaceId f : MR::getIncidentFaces( topology, liftedVerts ) )
        if ( RealGingiva::isFaceTurned(
                 MR::dirDblArea( topology, pointsBefore, f ), MR::dirDblArea( topology, points, f ) ) )
            ++turnedFaceCount;
    return turnedFaceCount;
}

} // namespace

namespace RealGingiva
{

BaseClearanceStats keepAboveBase(
    const MR::MeshTopology& topology, const MR::VertCoords& zeroStagePoints, const MR::Plane3f& basePlane,
    const MR::VertBitSet& movableVerts, const MR::VertBitSet& sharpVerts,
    const DataModel::DeformerParams::BaseClearance& params, MR::VertCoords& points )
{
    BaseClearanceStats stats;
    const float clearance = std::max( params.clearance, 0.f );
    // the zero stage puts the wall that dipped exactly onto the plane, and float noise leaves some of it a hair under
    const float sinkTolerance = 0.5f * clearance;
    const MR::VertBitSet sunkVerts = findSunkVerts( basePlane, movableVerts, points, sinkTolerance );
    if ( sunkVerts.none() )
        return stats;
    stats.sunkVertCount = int( sunkVerts.count() );
    stats.deepestBelowBase = findDeepestBelow( basePlane, sunkVerts, points );

    const MR::VertCoords sunkPoints = points;
    const MR::Plane3f liftPlane( basePlane.n, basePlane.d + clearance );
    const BaseLift baseLift =
        liftAndSpread( topology, zeroStagePoints, liftPlane, sunkVerts, movableVerts, params.spreadRadius, points );
    relaxByLift(
        topology, baseLift, sunkVerts, sharpVerts, clearance + sinkTolerance, params.smoothingIterations, points );

    const MR::VertBitSet remainingVerts = findSunkVerts( basePlane, baseLift.liftedVerts, points, 0.f );
    stats.remainingVertCount = int( remainingVerts.count() );
    for ( const MR::VertId v : remainingVerts )
        points[v] -= liftPlane.n * liftPlane.distance( points[v] );
    stats.turnedFaceCount = countTurnedFaces( topology, sunkPoints, points, baseLift.liftedVerts );
    return stats;
}

} // namespace RealGingiva
