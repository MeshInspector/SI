#include "RootClearance.h"

#include "CrownPatches.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshMath.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSurfaceDistance.h"

namespace RealGingiva
{

namespace
{

struct MovedRoot
{
    const MR::Mesh& toothMesh;
    // the tooth's box grown by the clearance: a vertex outside it cannot be too close
    MR::Box3f reachBox;
    // the same box where the tooth stands, a looser one, checked first so most vertices skip the transform
    MR::Box3f jawReachBox;
    MR::AffineXf3f zeroStageToTooth;
    MR::AffineXf3f targetToTooth;
    MR::Matrix3f toothToTargetLinear;
};

struct RootPush
{
    MR::Vector3f shift; // jaw-local
    float missingClearance = 0.f;
};

// below it a push along the gingiva's normal slides the vertex along the root rather than out of it
constexpr float cMinNormalCosine = 0.7f;
// relax-and-push rounds after the spreading ones: a coarse wall pushed vertex by vertex comes out faceted
constexpr int cSmoothingRounds = 3;

struct ClearanceSetting
{
    const std::vector<MovedRoot>& roots;
    const MR::MeshTopology& topology;
    const MR::VertCoords& zeroStagePoints;
    const MR::VertBitSet& movableVerts;
    const MR::VertScalars& marginDistances;
    const RootClearanceParams& params;
};

float vertMinClearance( const ClearanceSetting& setting, const MR::VertId v )
{
    const RootClearanceParams& params = setting.params;
    if ( params.marginTaper <= 0.f || setting.marginDistances.empty() )
        return params.minClearance;
    return params.minClearance * std::clamp( setting.marginDistances[v] / params.marginTaper, 0.f, 1.f );
}

// along its own normal the gingiva bulges over the root instead of being driven into the neighbouring one
MR::Vector3f chooseToothLocalShift(
    const MovedRoot& root, const MR::Vector3f& toothLocalPoint, const MR::SignedDistanceToMeshResult& targetDistance,
    const MR::Vector3f& outward, const float missingClearance, const MR::Vector3f& gingivaNormal )
{
    const MR::Vector3f toothLocalNormal = ( root.targetToTooth.A * gingivaNormal ).normalized();
    const float normalCosine = MR::dot( toothLocalNormal, outward );
    MR::Vector3f toothLocalShift = outward * missingClearance;
    if ( normalCosine > cMinNormalCosine )
    {
        const MR::Vector3f alongNormal = toothLocalNormal * ( missingClearance / normalCosine );
        // by the margin the normal can lead into the bulge of the crown instead of out of the root
        const auto distanceAlongNormal = MR::findSignedDistance( toothLocalPoint + alongNormal, root.toothMesh );
        if ( distanceAlongNormal && distanceAlongNormal->dist > targetDistance.dist + 0.5f * missingClearance )
            toothLocalShift = alongNormal;
    }
    return toothLocalShift;
}

// a vertex the zero stage had closer, even inside the tooth, is only kept from getting any closer
float findRequiredClearance(
    const MovedRoot& root, const ClearanceSetting& setting, const MR::VertId v, const float minClearance )
{
    if ( !setting.params.keepZeroStageShortfall )
        return minClearance;
    const auto zeroStageDistance =
        MR::findSignedDistance( root.zeroStageToTooth( setting.zeroStagePoints[v] ), root.toothMesh );
    return zeroStageDistance ? std::min( zeroStageDistance->dist, minClearance ) : minClearance;
}

std::optional<RootPush> pushOutOfRoot(
    const MovedRoot& root, const ClearanceSetting& setting, const MR::VertCoords& points, const MR::VertId v )
{
    if ( !root.jawReachBox.contains( points[v] ) )
        return std::nullopt;
    const MR::Vector3f toothLocalPoint = root.targetToTooth( points[v] );
    if ( !root.reachBox.contains( toothLocalPoint ) )
        return std::nullopt;
    const float minClearance = vertMinClearance( setting, v );
    const auto targetDistance = MR::findSignedDistance( toothLocalPoint, root.toothMesh );
    if ( !targetDistance || targetDistance->dist >= minClearance )
        return std::nullopt;
    const float requiredClearance = findRequiredClearance( root, setting, v, minClearance );
    if ( targetDistance->dist >= requiredClearance - 1e-3f )
        return std::nullopt;

    const MR::Vector3f fromRoot = toothLocalPoint - targetDistance->proj.point;
    const float fromRootLength = fromRoot.length();
    const MR::Vector3f outward = fromRootLength > 1e-5f
        ? fromRoot / ( targetDistance->dist < 0.f ? -fromRootLength : fromRootLength )
        : root.toothMesh.pseudonormal( targetDistance->mtp( root.toothMesh.topology ) ).normalized();
    const float missingClearance = requiredClearance - targetDistance->dist;
    const MR::Vector3f toothLocalShift = chooseToothLocalShift(
        root, toothLocalPoint, *targetDistance, outward, missingClearance, MR::normal( setting.topology, points, v ) );
    return RootPush{ root.toothToTargetLinear * toothLocalShift, missingClearance };
}

std::vector<MovedRoot> collectMovedRoots( const DataModel::GingivaDeformerInput& input, const float minClearance )
{
    std::vector<MovedRoot> roots;
    if ( !input.toothMeshes )
        return roots;
    for ( const auto toothMesh : *input.toothMeshes )
    {
        const ToothID tooth = toothMesh.id();
        if ( !*toothMesh || !input.zeroStageToothXfs.index()[tooth] || !input.targetToothXfs.index()[tooth] )
            continue;
        const MR::Box3f reachBox = ( *toothMesh )->getBoundingBox().expanded( MR::Vector3f::diagonal( minClearance ) );
        roots.push_back(
            { **toothMesh, reachBox, MR::transformed( reachBox, input.targetToothXfs[tooth] ),
              input.zeroStageToothXfs[tooth].inverse(), input.targetToothXfs[tooth].inverse(),
              input.targetToothXfs[tooth].A } );
    }
    return roots;
}

struct Intrusions
{
    MR::VertBitSet intrudedVerts;
    MR::VertCoords shifts; // the longest of the roots a vertex came into
    float worstMissingClearance = 0.f;
};

void recordPush( const MR::VertId v, const RootPush& push, Intrusions& intrusions, MR::VertScalars& missingClearances )
{
    if ( push.shift.lengthSq() > intrusions.shifts[v].lengthSq() )
        intrusions.shifts[v] = push.shift;
    missingClearances[v] = std::max( missingClearances[v], push.missingClearance );
    intrusions.intrudedVerts.set( v );
}

Intrusions findIntrusions( const ClearanceSetting& setting, const MR::VertCoords& points )
{
    Intrusions intrusions{ MR::VertBitSet( setting.movableVerts.size() ), MR::VertCoords( points.size() ) };
    MR::VertScalars missingClearances( points.size(), 0.f );
    for ( const MovedRoot& root : setting.roots )
        MR::BitSetParallelFor(
            setting.movableVerts,
            [&]( const MR::VertId v )
            {
                if ( const auto push = pushOutOfRoot( root, setting, points, v ) )
                    recordPush( v, *push, intrusions, missingClearances );
            } );
    for ( const MR::VertId v : intrusions.intrudedVerts )
        intrusions.worstMissingClearance = std::max( intrusions.worstMissingClearance, missingClearances[v] );
    return intrusions;
}

MR::Vector3f withoutInwardPart( const MR::Vector3f& shift, const MR::Vector3f& gingivaNormal )
{
    const float outwardPart = MR::dot( shift, gingivaNormal );
    return outwardPart < 0.f ? shift - gingivaNormal * outwardPart : shift;
}

MR::VertBitSet spreadShifts(
    const MR::MeshTopology& topology, const MR::VertBitSet& intruded, const MR::VertBitSet& movableVerts,
    const float spreadRadius, MR::VertCoords& shifts, MR::VertCoords& points )
{
    MR::VertBitSet spread = intruded;
    if ( spreadRadius > 0.f )
        MR::dilateRegion( topology, points, spread, spreadRadius );
    spread &= movableVerts;
    spread |= intruded;
    // the vertices just beyond the spread keep a zero shift, which is what the harmonic field fades to
    const MR::VertBitSet followingVerts = spread - intruded;
    if ( followingVerts.any() )
        MR::positionVertsSmoothlySharpBd(
            topology, shifts, MR::PositionVertsSmoothlyParams{ .region = &followingVerts } );
    // a push spread round a papilla would carry its other side inwards, into the root under it
    MR::BitSetParallelFor(
        followingVerts,
        [&]( const MR::VertId v ) { shifts[v] = withoutInwardPart( shifts[v], MR::normal( topology, points, v ) ); } );
    MR::BitSetParallelFor( spread, [&]( const MR::VertId v ) { points[v] += shifts[v]; } );
    return spread;
}

// the wall's own vertices: its rims on the scan and on the bottom stay where they are
MR::VertBitSet findMovableWallVerts( const MR::MeshTopology& topology, const MR::FaceBitSet& wallFaces )
{
    return MR::getIncidentVerts( topology, wallFaces ) -
        MR::getIncidentVerts( topology, topology.getValidFaces() - wallFaces );
}

MR::VertScalars computeRimDistances(
    const MR::Mesh& mesh, const MR::FaceBitSet& wallFaces, const MR::VertBitSet& movableVerts, const float rimTaper )
{
    if ( rimTaper <= 0.f )
        return {};
    const MR::VertBitSet rimVerts = MR::getIncidentVerts( mesh.topology, wallFaces ) - movableVerts;
    return MR::computeSurfaceDistances( mesh, rimVerts, rimTaper );
}

// the faces the pushes will reach, so only they are split
MR::FaceBitSet findWallFacesToPush(
    const MR::Mesh& mesh, const MR::FaceBitSet& wallFaces, const MR::VertBitSet& intrudedVerts,
    const float spreadRadius )
{
    MR::VertBitSet reachedVerts = intrudedVerts;
    if ( spreadRadius > 0.f )
        MR::dilateRegion( mesh, reachedVerts, spreadRadius );
    return MR::getIncidentFaces( mesh.topology, reachedVerts ) & wallFaces;
}

void splitWallFaces( MR::Mesh& mesh, MR::FaceBitSet& wallFaces, MR::FaceBitSet facesToSplit, const float edgeLength )
{
    // a needle by the rim, which is never split, would be split on and on: so the budget and the aspect limit
    constexpr float cMaxSplittableTriAspectRatio = 20.f;
    const int maxEdgeSplits = int( 2 * mesh.area( facesToSplit ) / MR::sqr( edgeLength ) );
    // the region's rim is not split, so the scan and the bottom next to the wall keep their faces
    MR::subdivideMesh(
        mesh,
        { .maxEdgeLen = edgeLength,
          .maxEdgeSplits = maxEdgeSplits,
          .region = &facesToSplit,
          .subdivideBorder = false,
          .maxSplittableTriAspectRatio = cMaxSplittableTriAspectRatio } );
    wallFaces |= facesToSplit;
}

// a mesh standing where the teeth are: its zero stage and its target are the same
struct StillTeethInput
{
    DataModel::RealGingivaMarkup noMarkup;
    DataModel::GingivaBasis noBasis;
    DataModel::GingivaDeformerInput input;

    StillTeethInput(
        const MR::Mesh& mesh, const DentalContainer<const MR::Mesh*>& toothMeshes,
        const DentalContainer<MR::AffineXf3f>& toothXfs )
      : input{
            .zeroStageMesh = mesh,
            .markup = noMarkup,
            .basis = noBasis,
            .zeroStageToothXfs = toothXfs,
            .targetToothXfs = toothXfs,
            .toothMeshes = &toothMeshes }
    {}
    // input refers to the members beside it
    StillTeethInput( const StillTeethInput& ) = delete;
    StillTeethInput& operator=( const StillTeethInput& ) = delete;
};

} // namespace

RootClearanceStats keepClearOfStillTeeth(
    MR::Mesh& mesh, const MR::VertBitSet& movableVerts, const DentalContainer<const MR::Mesh*>& toothMeshes,
    const DentalContainer<MR::AffineXf3f>& toothXfs, const MR::VertScalars& marginDistances,
    const RootClearanceParams& params )
{
    const StillTeethInput stillTeeth( mesh, toothMeshes, toothXfs );
    MR::VertCoords points = mesh.points;
    const RootClearanceStats stats =
        keepClearOfRoots( stillTeeth.input, mesh.topology, movableVerts, {}, marginDistances, params, points );
    mesh.points = std::move( points );
    mesh.invalidateCaches();
    return stats;
}

RootClearanceStats keepWallClearOfRoots(
    MR::Mesh& mesh, MR::FaceBitSet& wallFaces, const DentalContainer<const MR::Mesh*>& toothMeshes,
    const DentalContainer<MR::AffineXf3f>& toothXfs, const DataModel::WallRootClearanceParams& params )
{
    const RootClearanceParams clearanceParams{
        .minClearance = params.minClearance,
        .marginTaper = params.rimTaper,
        .spreadRadius = params.spreadRadius,
        .iterations = params.iterations,
        .keepZeroStageShortfall = false };
    const StillTeethInput stillTeeth( mesh, toothMeshes, toothXfs );
    const std::vector<MovedRoot> roots = collectMovedRoots( stillTeeth.input, std::max( params.minClearance, 0.f ) );
    if ( roots.empty() )
        return {};

    const MR::VertBitSet movableVerts = findMovableWallVerts( mesh.topology, wallFaces );
    const MR::VertScalars rimDistances = computeRimDistances( mesh, wallFaces, movableVerts, params.rimTaper );
    const ClearanceSetting setting{ roots, mesh.topology, mesh.points, movableVerts, rimDistances, clearanceParams };
    const MR::VertBitSet intrudedVerts = findIntrusions( setting, mesh.points ).intrudedVerts;
    if ( intrudedVerts.none() )
        return {};

    if ( params.edgeLength > 0.f )
        splitWallFaces(
            mesh, wallFaces, findWallFacesToPush( mesh, wallFaces, intrudedVerts, params.spreadRadius ),
            params.edgeLength );

    const MR::VertBitSet splitMovableVerts = findMovableWallVerts( mesh.topology, wallFaces );
    return keepClearOfStillTeeth(
        mesh, splitMovableVerts, toothMeshes, toothXfs,
        computeRimDistances( mesh, wallFaces, splitMovableVerts, params.rimTaper ), clearanceParams );
}

RootClearanceStats keepClearOfRoots(
    const DataModel::GingivaDeformerInput& input, const MR::MeshTopology& topology, const MR::VertBitSet& movableVerts,
    const MR::VertBitSet& sharpVerts, const MR::VertScalars& marginDistances, const RootClearanceParams& params,
    MR::VertCoords& points )
{
    RootClearanceStats stats;
    const std::vector<MovedRoot> roots = collectMovedRoots( input, std::max( params.minClearance, 0.f ) );
    if ( roots.empty() || movableVerts.none() )
        return stats;

    const ClearanceSetting setting{ roots,        topology,        input.zeroStageMesh.points,
                                    movableVerts, marginDistances, params };
    Intrusions intrusions = findIntrusions( setting, points );
    stats.intrudedVertCount = int( intrusions.intrudedVerts.count() );
    stats.worstMissingBefore = intrusions.worstMissingClearance;

    MR::VertBitSet movedVerts( points.size() );
    for ( int round = 0; round < params.iterations && intrusions.intrudedVerts.any(); ++round )
    {
        movedVerts |= spreadShifts(
            topology, intrusions.intrudedVerts, movableVerts, params.spreadRadius, intrusions.shifts, points );
        intrusions = findIntrusions( setting, points );
    }
    // a smoothing round ends with a bare push: by the folded collar a spread one carries vertices back in
    for ( int round = 0; round < cSmoothingRounds && movedVerts.any(); ++round )
    {
        RealGingiva::smoothRegion( topology, points, movedVerts - sharpVerts, false, 1 );
        intrusions = findIntrusions( setting, points );
        for ( const MR::VertId v : intrusions.intrudedVerts )
            points[v] += intrusions.shifts[v];
        movedVerts |= intrusions.intrudedVerts;
    }
    if ( movedVerts.any() )
        intrusions = findIntrusions( setting, points );
    stats.remainingVertCount = int( intrusions.intrudedVerts.count() );
    stats.worstMissingAfter = intrusions.worstMissingClearance;
    return stats;
}

} // namespace RealGingiva
