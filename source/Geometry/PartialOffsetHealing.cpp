#include "PartialOffsetHealing.h"

#include "Utils/Logs.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRBuffer.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMeshBoolean.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshDecimate.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRVoxels/MROffset.h"

#include <chrono>
#include <limits>

namespace PartialOffsetHealing
{

namespace
{

constexpr float cCoverDecimationError = 0.25f; // of the voxel size
constexpr float cSettleCheckDistance = 1.f; // mm round the settled region checked for self-intersections

constexpr std::string_view cNothingToCover =
    "Partial offset healing: nothing to cover away from kept vertices and the boundary";

enum class NearKept
{
    CutBack, // the faces within reach of the cover from a kept vertex are left out of the region
    Skipped // a region with any such face is left whole
};

struct CoveredRegions
{
    MR::FaceBitSet faces;
    int coveredCount = 0;
    int nearKeptCount = 0;
};

MR::VertBitSet findAvoidedVerts( const MR::MeshTopology& topology, const MR::VertBitSet* keptVerts )
{
    MR::VertBitSet avoidedVerts = MR::getBoundaryVerts( topology );
    MR::expand( topology, avoidedVerts );
    if ( keptVerts )
        avoidedVerts |= *keptVerts;
    return avoidedVerts;
}

// the cover stands `offset` off its region and its voxels round it further, so a kept vertex is kept by distance
MR::FaceBitSet findAvoidedFaces( const MR::Mesh& mesh, const MR::VertBitSet* keptVerts, const Params& params )
{
    MR::FaceBitSet avoidedFaces = MR::getIncidentFaces( mesh.topology, findAvoidedVerts( mesh.topology, keptVerts ) );
    if ( avoidedFaces.any() )
        MR::dilateRegion( mesh, avoidedFaces, params.offset + 2 * params.voxelSize );
    return avoidedFaces;
}

CoveredRegions selectCoveredRegions(
    const MR::Mesh& mesh, const MR::FaceBitSet& problemFaces, const int expandHops, const MR::FaceBitSet& avoidedFaces,
    const NearKept nearKept )
{
    MR::FaceBitSet widened = problemFaces & mesh.topology.getValidFaces();
    MR::expand( mesh.topology, widened, std::max( expandHops, 0 ) );

    CoveredRegions regions;
    regions.faces.resize( mesh.topology.faceSize() );
    for ( const MR::FaceBitSet& region : MR::MeshComponents::getAllComponents(
              MR::MeshPart( mesh, &widened ), MR::MeshComponents::FaceIncidence::PerVertex ) )
    {
        const bool reachesKept = region.intersects( avoidedFaces );
        regions.nearKeptCount += int( reachesKept );
        if ( !reachesKept )
            regions.faces |= region;
        else if ( nearKept == NearKept::CutBack )
            regions.faces |= region - avoidedFaces;
    }
    regions.coveredCount = int( MR::MeshComponents::getNumComponents(
        MR::MeshPart( mesh, &regions.faces ), MR::MeshComponents::FaceIncidence::PerVertex ) );
    return regions;
}

// the unsigned offset of a folded region also wraps the pocket inside the fold, a void the union must not keep
MR::Expected<MR::Mesh> makeCover( const MR::Mesh& mesh, const MR::FaceBitSet& coveredFaces, const Params& params )
{
    MR::GeneralOffsetParameters offsetParams;
    offsetParams.voxelSize = params.voxelSize;
    offsetParams.signDetectionMode = MR::SignDetectionMode::Unsigned;
    offsetParams.mode = MR::OffsetMode::Smooth;
    auto cover = MR::generalOffsetMesh( MR::MeshPart( mesh, &coveredFaces ), params.offset, offsetParams );
    if ( !cover )
        return cover;

    MR::FaceBitSet voids;
    for ( const MR::FaceBitSet& component : MR::MeshComponents::getAllComponents( *cover ) )
        if ( cover->volume( &component ) < 0 )
            voids |= component;
    if ( voids.any() )
        cover->deleteFaces( voids );
    // a fine grid gives a cover of hundreds of thousands of faces, which the stage would otherwise keep
    cover->packOptimally();
    MR::DecimateSettings decimateSettings;
    decimateSettings.maxError = cCoverDecimationError * params.voxelSize;
    decimateSettings.packMesh = true;
    decimateSettings.subdivideParts = 64;
    decimateSettings.minFacesInPart = 5000;
    MR::decimateMesh( *cover, decimateSettings );
    return cover;
}

MR::FaceMap mapFacesToInput(
    const MR::Mesh& mesh, const MR::FaceBitSet& coveredFaces, const MR::Mesh& healedMesh,
    const MR::BooleanResultMapper& mapper, MR::FaceBitSet& coverFaces )
{
    MR::FaceMap newToOldFaces = mapper.getNew2OldFaceMap( MR::BooleanResultMapper::MapObject::A );
    newToOldFaces.resize( healedMesh.topology.faceSize() );
    coverFaces = healedMesh.topology.getValidFaces();
    for ( const MR::FaceId f : healedMesh.topology.getValidFaces() )
        if ( newToOldFaces[f] )
            coverFaces.reset( f );
    mapUnmappedFacesByProjection( healedMesh, MR::MeshPart( mesh, &coveredFaces ), newToOldFaces );
    return newToOldFaces;
}

size_t countSelfCollidingFaces( const MR::Mesh& mesh, const MR::FaceBitSet& checkedFaces )
{
    const auto selfCollidingFaces = MR::findSelfCollidingTrianglesBS( MR::MeshPart( mesh, &checkedFaces ) );
    return selfCollidingFaces ? selfCollidingFaces->count() : std::numeric_limits<size_t>::max();
}

MR::FaceBitSet findCheckedFaces( const MR::Mesh& mesh, const MR::FaceBitSet& settledFaces )
{
    MR::FaceBitSet checkedFaces = settledFaces;
    MR::dilateRegion( mesh, checkedFaces, cSettleCheckDistance );
    return checkedFaces;
}

void dropDecimatedElements( Healed& healed )
{
    const MR::MeshTopology& topology = healed.mesh.topology;
    for ( MR::FaceId f( 0 ); f < healed.newToOldFaces.size(); ++f )
        if ( !topology.hasFace( f ) )
            healed.newToOldFaces[f] = MR::FaceId{};
    for ( MR::VertId& v : healed.oldToNewVerts )
        if ( v && !topology.hasVert( v ) )
            v = MR::VertId{};
    healed.coverFaces &= topology.getValidFaces();
}

// the region border is held so the faces round it keep their shape
void decimateSettledRegion( Healed& healed, MR::FaceBitSet& settledFaces, const Params& params )
{
    const size_t selfCollidingBefore =
        countSelfCollidingFaces( healed.mesh, findCheckedFaces( healed.mesh, settledFaces ) );
    MR::Mesh undecimatedMesh = healed.mesh;
    const MR::FaceBitSet undecimatedFaces = settledFaces;
    MR::DecimateSettings decimateSettings;
    decimateSettings.maxError = cCoverDecimationError * params.voxelSize;
    decimateSettings.region = &settledFaces;
    decimateSettings.touchNearBdEdges = false;
    MR::decimateMesh( healed.mesh, decimateSettings );
    if ( countSelfCollidingFaces( healed.mesh, findCheckedFaces( healed.mesh, settledFaces ) ) > selfCollidingBefore )
    {
        healed.mesh = std::move( undecimatedMesh );
        settledFaces = undecimatedFaces;
        return;
    }
    dropDecimatedElements( healed );
    healed.settleDecimated = true;
}

// a plain relax also fills the crease between a crown and the gingiva, so a vertex here only sinks or slides
void relaxInwardOnly( MR::Mesh& mesh, const MR::VertBitSet& relaxedVerts, const int iterations )
{
    MR::MeshRelaxParams relaxParams;
    relaxParams.region = &relaxedVerts;
    MR::VertCoords relaxedPoints;
    for ( int iteration = 0; iteration < iterations; ++iteration )
    {
        relaxedPoints = mesh.points;
        MR::relax( mesh.topology, relaxedPoints, relaxParams );
        MR::BitSetParallelFor(
            relaxedVerts,
            [&]( const MR::VertId v )
            {
                const MR::Vector3f normal = mesh.normal( v );
                MR::Vector3f shift = relaxedPoints[v] - mesh.points[v];
                if ( const float outward = MR::dot( shift, normal ); outward > 0.f )
                    shift -= normal * outward;
                relaxedPoints[v] = mesh.points[v] + shift;
            } );
        mesh.points = std::move( relaxedPoints );
    }
    mesh.invalidateCaches();
}

void relaxSettledRegion( Healed& healed, const MR::FaceBitSet& settledFaces, const Params& params )
{
    MR::Mesh& mesh = healed.mesh;
    MR::VertBitSet relaxedVerts = MR::getInnerVerts( mesh.topology, healed.coverFaces );
    relaxedVerts -= MR::getBoundaryVerts( mesh.topology );
    if ( relaxedVerts.none() )
        return;
    const MR::FaceBitSet checkedFaces = findCheckedFaces( mesh, settledFaces );
    const size_t selfCollidingBefore = countSelfCollidingFaces( mesh, checkedFaces );
    MR::VertCoords lastValidPoints = mesh.points;
    for ( int round = 0; round < params.settleRounds; ++round )
    {
        relaxInwardOnly( mesh, relaxedVerts, params.settleRelaxIterations );
        if ( countSelfCollidingFaces( mesh, checkedFaces ) > selfCollidingBefore )
        {
            mesh.points = std::move( lastValidPoints );
            mesh.invalidateCaches();
            return;
        }
        lastValidPoints = mesh.points;
        ++healed.settledRounds;
    }
}

void settleCovers( Healed& healed, const MR::FaceBitSet& avoidedFaces, const Params& params )
{
    if ( params.settleHops <= 0 || healed.coverFaces.none() )
        return;
    MR::FaceBitSet settledFaces = healed.coverFaces;
    MR::expand( healed.mesh.topology, settledFaces, params.settleHops );
    settledFaces -= mapToHealedFaces( avoidedFaces, healed.newToOldFaces );
    decimateSettledRegion( healed, settledFaces, params );
    if ( params.settleRounds > 0 && params.settleRelaxIterations > 0 )
        relaxSettledRegion( healed, settledFaces, params );
}

MR::Expected<Healed> coverRegions(
    const MR::Mesh& mesh, const MR::FaceBitSet& problemFaces, const int expandHops, const Params& params,
    const MR::FaceBitSet& avoidedFaces, const NearKept nearKept )
{
    const CoveredRegions regions = selectCoveredRegions( mesh, problemFaces, expandHops, avoidedFaces, nearKept );
    if ( regions.faces.none() )
        return MR::unexpected( std::string( cNothingToCover ) );

    auto cover = makeCover( mesh, regions.faces, params );
    if ( !cover )
        return MR::unexpected( "Partial offset healing: no cover: " + cover.error() );

    MR::BooleanResultMapper mapper;
    MR::BooleanResult united = MR::boolean( mesh, *cover, MR::BooleanOperation::Union, nullptr, &mapper );
    if ( !united.valid() )
        return MR::unexpected(
            fmt::format(
                "Partial offset healing: the cover at {} hops does not unite with the mesh: {}", expandHops,
                united.errorString ) );

    Healed healed;
    healed.newToOldFaces = mapFacesToInput( mesh, regions.faces, united.mesh, mapper, healed.coverFaces );
    healed.oldToNewVerts = mapper.getMaps( MR::BooleanResultMapper::MapObject::A ).old2newVerts;
    healed.mesh = std::move( united.mesh );
    healed.coveredRegionCount = regions.coveredCount;
    healed.nearKeptRegionCount = regions.nearKeptCount;
    healed.nearKeptCut = nearKept == NearKept::CutBack;
    healed.expandHops = expandHops;
    settleCovers( healed, avoidedFaces, params );
    return healed;
}

MR::Expected<Healed> coverWideningRegions(
    const MR::Mesh& mesh, const MR::FaceBitSet& problemFaces, const Params& params, const MR::FaceBitSet& avoidedFaces,
    const NearKept nearKept )
{
    auto healed = coverRegions( mesh, problemFaces, params.expandHops, params, avoidedFaces, nearKept );
    int expandHops = std::max( params.expandHops, 1 );
    while ( !healed && healed.error() != cNothingToCover && expandHops * 2 <= params.maxExpandHops )
    {
        expandHops *= 2;
        healed = coverRegions( mesh, problemFaces, expandHops, params, avoidedFaces, nearKept );
    }
    return healed;
}

bool reachesAvoidedFaces(
    const MR::Mesh& mesh, const MR::FaceBitSet& problemFaces, const Params& params, const MR::FaceBitSet& avoidedFaces )
{
    MR::FaceBitSet widest = problemFaces & mesh.topology.getValidFaces();
    MR::expand( mesh.topology, widest, std::max( params.maxExpandHops, params.expandHops ) );
    return widest.intersects( avoidedFaces );
}

} // namespace

MR::Expected<Healed> healByPartialOffset(
    const MR::Mesh& mesh, const MR::FaceBitSet& problemFaces, const Params& params, const MR::VertBitSet* keptVerts )
{
    const auto start = std::chrono::steady_clock::now();
    const MR::FaceBitSet avoidedFaces = findAvoidedFaces( mesh, keptVerts, params );
    auto healed = coverWideningRegions( mesh, problemFaces, params, avoidedFaces, NearKept::CutBack );
    // a cut back region may end its cover on a crossing the union cannot get through, which a whole one does not
    if ( !healed && reachesAvoidedFaces( mesh, problemFaces, params, avoidedFaces ) )
        healed = coverWideningRegions( mesh, problemFaces, params, avoidedFaces, NearKept::Skipped );
    if ( healed )
        Logs::info(
            "Partial offset healing: {} regions covered at {} hops, {} reaching kept vertices {}; the covers gave {} "
            "faces, settled {} decimation and {} of {} relax rounds, in {:.2f} s",
            healed->coveredRegionCount, healed->expandHops, healed->nearKeptRegionCount,
            healed->nearKeptCut ? "cut back" : "left", healed->coverFaces.count(),
            healed->settleDecimated ? "with" : "without", healed->settledRounds, params.settleRounds,
            std::chrono::duration<double>( std::chrono::steady_clock::now() - start ).count() );
    return healed;
}

MR::Expected<std::optional<Healed>> healSelfIntersections(
    const MR::Mesh& mesh, const Params& params, const MR::VertBitSet* keptVerts, const MR::FaceBitSet* region )
{
    std::optional<Healed> healedIfAny;
    const auto selfCollidingFaces = MR::findSelfCollidingTrianglesBS( MR::MeshPart( mesh, region ) );
    if ( !selfCollidingFaces )
        return MR::unexpected( selfCollidingFaces.error() );
    if ( selfCollidingFaces->any() )
    {
        auto healed = healByPartialOffset( mesh, *selfCollidingFaces, params, keptVerts );
        if ( !healed )
            return MR::unexpected(
                fmt::format( "{} self-intersecting faces left: {}", selfCollidingFaces->count(), healed.error() ) );
        healedIfAny = std::move( *healed );
    }
    return healedIfAny;
}

void mapUnmappedFacesByProjection( const MR::Mesh& mesh, const MR::MeshPart& original, MR::FaceMap& newToOldFaces )
{
    newToOldFaces.resize( mesh.topology.faceSize() );
    MR::FaceBitSet unmappedFaces( mesh.topology.faceSize() );
    for ( const MR::FaceId f : mesh.topology.getValidFaces() )
        if ( !newToOldFaces[f] )
            unmappedFaces.set( f );
    MR::BitSetParallelFor(
        unmappedFaces, [&]( const MR::FaceId f )
        { newToOldFaces[f] = MR::findProjection( mesh.triCenter( f ), original ).proj.face; } );
}

MR::FaceBitSet mapToHealedFaces( const MR::FaceBitSet& oldFaces, const MR::FaceMap& newToOldFaces )
{
    MR::FaceBitSet newFaces( newToOldFaces.size() );
    for ( MR::FaceId f( 0 ); f < newToOldFaces.size(); ++f )
        if ( const MR::FaceId oldFace = newToOldFaces[f];
             oldFace && oldFace < oldFaces.size() && oldFaces.test( oldFace ) )
            newFaces.set( f );
    return newFaces;
}

} // namespace PartialOffsetHealing
