#include "CrossingCleanup.h"

#include "MRMesh/MRExpandShrink.h"

#include <optional>

namespace
{

struct CrossingCut
{
    MR::FaceBitSet crossingFaces; // every face of a new crossing
    MR::FaceBitSet cutFaces; // of those, the faces cut
    MR::FaceBitSet protectedFaces; // cut neither for a crossing nor a spike, nor reached by the widening of a cut
};

std::string describeCleanup( const RealGingiva::CollarCleanup& cleanup )
{
    return fmt::format(
        "{} faces with too long edges, {} newly self-intersecting, {} in spikes; {} cut out with {} in thin strips, {} "
        "closed over islands, {} left at holes, {} kept round the crown edge and {} rims bridged; filled anew with {} "
        "({} under the crowns), {} vertices of the fill kept unrelaxed; longest edge {:.2f} -> {:.2f} mm",
        cleanup.longEdgeFaceCount, cleanup.selfIntersectingFaceCount, cleanup.spikeFaceCount,
        cleanup.removedFaces.count(), cleanup.stripFaceCount, cleanup.islandFaceCount, cleanup.droppedAtHolesFaceCount,
        cleanup.keptAtCrownEdgeFaceCount, cleanup.bridgedRimCount, cleanup.newFaces.count(), cleanup.crownFillFaceCount,
        cleanup.relaxRevertedVertCount, cleanup.longestEdgeBefore, cleanup.longestEdgeAfter );
}

// a later pass that filled its cut with many more faces than it took; one that would cut more gives up before cutting
bool isRunaway( const RealGingiva::CollarCleanup& cleanup )
{
    return cleanup.newFaces.count() > 2 * cleanup.removedFaces.count();
}

// in a crossing the outer surface the roots pushed out is kept and the other face cut; both if both are of it
MR::FaceBitSet selectFacesOffOuterSurface( const std::vector<MR::FaceFace>& pairs, const MR::FaceBitSet& outerFaces )
{
    MR::FaceBitSet cutFaces;
    for ( const MR::FaceFace& pair : pairs )
    {
        const bool aOuter = MR::contains( outerFaces, pair.aFace );
        const bool bOuter = MR::contains( outerFaces, pair.bFace );
        if ( !aOuter || bOuter )
            cutFaces.autoResizeSet( pair.aFace );
        if ( !bOuter || aOuter )
            cutFaces.autoResizeSet( pair.bFace );
    }
    return cutFaces;
}

MR::FaceBitSet facesCreatedSince( const MR::MeshTopology& topology, const size_t faceCountBefore )
{
    MR::FaceBitSet createdFaces = topology.getValidFaces();
    createdFaces.reset( MR::FaceId( 0 ), std::min( faceCountBefore, createdFaces.size() ) );
    return createdFaces;
}

// the pairs with a face of `faces`
std::vector<MR::FaceFace> selectPairsTouching( std::vector<MR::FaceFace> pairs, const MR::FaceBitSet& faces )
{
    std::erase_if(
        pairs, [&faces]( const MR::FaceFace& pair )
        { return !MR::contains( faces, pair.aFace ) && !MR::contains( faces, pair.bFace ); } );
    return pairs;
}

bool isCancelled( const RealGingiva::CrossingCleanupContext& context )
{
    return context.cancelled && context.cancelled->load( std::memory_order_relaxed );
}

// the zone's pairs of faces newly crossing, if self-intersections are fixed; with `lastFill`, only its crossings
MR::Expected<std::vector<MR::FaceFace>> findZoneCrossings(
    const MR::Mesh& mesh, const MR::FaceBitSet& zone, const MR::FaceBitSet* lastFill,
    const DataModel::DeformerParams::Cleanup& params, const RealGingiva::CrossingCleanupContext& context )
{
    if ( !params.fixSelfIntersections )
        return std::vector<MR::FaceFace>{};
    const MR::FaceBitSet liveZone = zone & mesh.topology.getValidFaces();
    if ( lastFill )
        return RealGingiva::findNewCrossingPairsOfFill( mesh, liveZone, *context.referenceCrossings, *lastFill );
    return RealGingiva::findNewSelfIntersectingPairs( mesh, liveZone, *context.referenceCrossings );
}

// the faces of the crossings cut, by what is worth keeping, and the faces kept from the cut
CrossingCut chooseCrossingCut(
    const std::vector<MR::FaceFace>& pairs, const MR::MeshTopology& topology, const DataModel::GingivaRegions& regions,
    const MR::FaceBitSet& zone, const MR::FaceBitSet& fills, const int pass,
    const DataModel::DeformerParams::Cleanup& params )
{
    const MR::FaceBitSet outerFaces = zone - regions.crown - regions.interproximal - fills;
    CrossingCut crossingCut;
    crossingCut.crossingFaces = RealGingiva::facesInPairs( pairs );
    crossingCut.crossingFaces.resize( topology.faceSize() );
    // a later pass cuts both faces: the fill it cuts again would only be laid back across the face it crossed
    crossingCut.cutFaces = pass == 0 ? selectFacesOffOuterSurface( pairs, outerFaces ) : crossingCut.crossingFaces;
    crossingCut.cutFaces.resize( topology.faceSize() );
    if ( pass == 0 )
    {
        crossingCut.protectedFaces = outerFaces;
        MR::FaceBitSet cutProtectedFaces = crossingCut.cutFaces & crossingCut.protectedFaces;
        MR::expand( topology, cutProtectedFaces, std::max( params.expandHops, 0 ) );
        crossingCut.protectedFaces -= cutProtectedFaces;
    }
    if ( !params.cutsOuterGingiva )
    {
        crossingCut.cutFaces -= outerFaces;
        crossingCut.protectedFaces |= outerFaces;
    }
    return crossingCut;
}

// one pass over the crowns and the collar, cut and filled at once, returning the fill; `lastFill` on a later pass
MR::Expected<RealGingiva::CollarCleanup> cleanUpPass(
    MR::Mesh& mesh, DataModel::GingivaRegions& regions, const MR::FaceBitSet& zone, const CrossingCut& crossingCut,
    const int pass, const MR::FaceBitSet* lastFill, const size_t lastCutFaceCount,
    const DataModel::DeformerParams::Cleanup& params, const RealGingiva::CrossingCleanupContext& context )
{
    const MR::FaceBitSet scanFoldFaces =
        lastFill ? RealGingiva::facesInPairs( *context.referenceCrossings ) - *lastFill : MR::FaceBitSet{};
    auto cleanup = RealGingiva::cleanUpCollar(
        mesh, *context.referenceMesh, zone, crossingCut.cutFaces,
        // a later pass is only for the crossings of the fill before it
        { .refillLongEdges = params.refillLongEdges && pass == 0,
          .longEdgeFactor = params.longEdgeFactor,
          .crownEdgeLength = context.crownEdgeLength,
          .spikeAngleDeg = params.fixSelfIntersections && pass == 0 ? params.spikeAngle : 0.f,
          .expandHops = params.expandHops,
          .stripHops = params.stripHops,
          // no crown stands on the margin of a missing tooth, so a strip there is only the hinge of a fold
          .stripsAlwaysCutAt = params.cutLongStripsAtMissingTeeth ? context.missingToothPatches : nullptr,
          .edgeLength = context.collarEdgeLength,
          .relaxIterations = params.refillRelaxIterations,
          .fill = params.cutFill,
          .crownFaces = &regions.crown,
          .keepsCrownEdge = params.keepsMargin,
          // between the teeth the margin is let go: a fold there is cut through it, and its fill joins either side
          .crownEdgeLooseAt = &regions.interproximal,
          .inheritedMarkings = { &regions.interproximal },
          .keptFaces = lastFill ? &scanFoldFaces : nullptr,
          .outerFaces = crossingCut.protectedFaces.any() ? &crossingCut.protectedFaces : nullptr,
          // a later pass that cuts more than the one before is not converging, and its fill would only be undone
          .lastPassCutFaceCount = lastCutFaceCount,
          // as with an open patch under a crown, what the stage bakes or exports keeps the fill
          .leavesSelfIntersectionCutsOpen = params.leaveSelfIntersectionCutsOpen && context.isRealTime,
          .measuresLongestEdge = !context.isRealTime } );
    if ( !cleanup )
        return MR::unexpected( std::move( cleanup.error() ) );
    // a pass whose every flagged face was left where it is is logged too: the long edges stayed there
    const bool flaggedAny =
        cleanup->longEdgeFaceCount > 0 || cleanup->selfIntersectingFaceCount > 0 || cleanup->spikeFaceCount > 0;
    if ( cleanup->givenUpCutFaceCount == 0 && flaggedAny )
    {
        if ( !context.isRealTime )
            Logs::info( "{}, pass {}: {}", context.logName, pass + 1, describeCleanup( *cleanup ) );
        else
            Logs::trace( "{} on a dragged frame, pass {}: {}", context.logName, pass + 1, describeCleanup( *cleanup ) );
    }
    return cleanup;
}

struct PassStart
{
    MR::Mesh mesh;
    DataModel::GingivaRegions regions;
};

} // namespace

namespace RealGingiva
{

MR::Expected<void> cleanUpCrossings(
    MR::Mesh& mesh, DataModel::GingivaRegions& regions, MR::FaceBitSet& zone,
    const DataModel::DeformerParams::Cleanup& params, const CrossingCleanupContext& context )
{
    if ( !params.refillLongEdges && !params.fixSelfIntersections )
        return {};
    assert( context.referenceMesh && context.referenceCrossings );
    const int passCount = params.fixSelfIntersections ? std::max( params.passes, 1 ) : 1;
    MR::FaceBitSet lastFill;
    MR::FaceBitSet fills;
    size_t lastCutFaceCount = 0;
    for ( int pass = 0; pass < passCount; ++pass )
    {
        if ( isCancelled( context ) )
            return MR::unexpectedOperationCanceled();
        const auto newCrossingPairs = findZoneCrossings( mesh, zone, pass > 0 ? &lastFill : nullptr, params, context );
        if ( !newCrossingPairs )
            return MR::unexpected( std::move( newCrossingPairs.error() ) );
        const CrossingCut crossingCut =
            chooseCrossingCut( *newCrossingPairs, mesh.topology, regions, zone, fills, pass, params );
        // more crossings than the pass before cut means a fill crossing itself, which cutting it again only grows
        if ( pass > 0 && ( crossingCut.crossingFaces.none() || crossingCut.crossingFaces.count() > lastCutFaceCount ) )
            break;
        const size_t faceCountBeforePass = mesh.topology.faceSize();
        std::optional<PassStart> passStart;
        if ( pass > 0 )
            passStart = PassStart{ mesh, regions };
        auto cleanup = cleanUpPass(
            mesh, regions, zone, crossingCut, pass, pass > 0 ? &lastFill : nullptr, lastCutFaceCount, params, context );
        if ( !cleanup )
            return MR::unexpected( std::move( cleanup.error() ) );
        if ( cleanup->newFaces.none() )
        {
            if ( cleanup->givenUpCutFaceCount > 0 )
                Logs::info(
                    "{}, pass {} given up: {} faces to cut after {} the pass before", context.logName, pass + 1,
                    cleanup->givenUpCutFaceCount, lastCutFaceCount );
            break;
        }
        if ( passStart && isRunaway( *cleanup ) )
        {
            // a fill over a crumpled one comes out ever denser, and the pass after it would cut that whole fill again
            Logs::info(
                "{}, pass {} undone: {} faces cut after {} the pass before, filled with {}", context.logName, pass + 1,
                cleanup->removedFaces.count(), lastCutFaceCount, cleanup->newFaces.count() );
            mesh = std::move( passStart->mesh );
            regions = std::move( passStart->regions );
            break;
        }
        if ( context.onPass )
            context.onPass( pass, *cleanup, passStart ? &passStart->mesh : nullptr );
        // a split rim also halves the zone faces outside the fill, and their halves get new ids
        zone |= facesCreatedSince( mesh.topology, faceCountBeforePass );
        lastCutFaceCount = cleanup->removedFaces.count();
        fills |= cleanup->newFaces;
        lastFill = std::move( cleanup->newFaces );
    }
    if ( isCancelled( context ) )
        return MR::unexpectedOperationCanceled();
    return {};
}

MR::Expected<MR::FaceBitSet> refillWallCrossings(
    MR::Mesh& mesh, DataModel::GingivaRegions& regions, const MR::FaceBitSet& zone,
    const DataModel::DeformerParams::Cleanup& params, const CrossingCleanupContext& context )
{
    if ( !params.fixSelfIntersections )
        return MR::FaceBitSet{};
    const MR::MeshTopology& topology = mesh.topology;
    const MR::FaceBitSet wallFaces = regions.wall & topology.getValidFaces();
    if ( wallFaces.none() )
        return MR::FaceBitSet{};
    const MR::FaceBitSet wallZone = ( zone | wallFaces ) & topology.getValidFaces();
    auto pairs = findNewSelfIntersectingPairs( mesh, wallZone, *context.referenceCrossings );
    if ( !pairs )
        return MR::unexpected( std::move( pairs.error() ) );
    MR::FaceBitSet crossingFaces = facesInPairs( selectPairsTouching( std::move( *pairs ), wallFaces ) );
    if ( crossingFaces.none() )
        return MR::FaceBitSet{};
    crossingFaces.resize( topology.faceSize() );
    auto cleanup = cleanUpCollar(
        mesh, *context.referenceMesh, wallZone, crossingFaces,
        { .expandHops = params.expandHops,
          .stripHops = params.stripHops,
          .edgeLength = context.collarEdgeLength,
          .relaxIterations = params.refillRelaxIterations,
          .fill = params.cutFill,
          .crownFaces = &regions.crown,
          .keepsCrownEdge = params.keepsMargin,
          .crownEdgeLooseAt = &regions.interproximal,
          .inheritedMarkings = { &regions.interproximal, &regions.wall },
          .leavesSelfIntersectionCutsOpen = params.leaveSelfIntersectionCutsOpen && context.isRealTime } );
    if ( !cleanup )
        return MR::unexpected( std::move( cleanup.error() ) );
    if ( cleanup->removedFaces.none() )
        return MR::FaceBitSet{};
    regions.restoreBottomBoundary( mesh.topology );
    if ( !context.isRealTime )
        Logs::info( "{}, the wall: {}", context.logName, describeCleanup( *cleanup ) );
    return std::move( cleanup->newFaces );
}

} // namespace RealGingiva
