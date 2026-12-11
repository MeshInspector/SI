#include "CollarCleanup.h"

#include "CrownPatches.h"
#include "MarginRings.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRConstants.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMapOrHashMap.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshMetrics.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"

namespace RealGingiva
{

namespace
{

// each round takes back the vertices around the faces the relax still turns, and a wider ring of them
constexpr int cMaxRevertRounds = 5;

bool hasLongEdge(
    const MR::Mesh& mesh, const MR::Mesh& zeroStageMesh, const CollarCleanupParams& params, const MR::FaceId f )
{
    const bool inCrown = params.crownFaces && MR::contains( *params.crownFaces, f );
    const float zoneEdgeLength = inCrown ? std::max( params.crownEdgeLength, params.edgeLength ) : params.edgeLength;
    bool found = false;
    for ( const MR::EdgeId e : MR::leftRing( mesh.topology, f ) )
    {
        // an edge a refill under the crowns made has no zero-stage length to compare with
        const bool onZeroStage =
            e.undirected() < zeroStageMesh.topology.undirectedEdgeSize() && zeroStageMesh.topology.hasEdge( e );
        const float referenceLength = std::max( onZeroStage ? zeroStageMesh.edgeLength( e ) : 0.f, zoneEdgeLength );
        found = found || mesh.edgeLength( e ) > params.longEdgeFactor * referenceLength;
    }
    return found;
}

MR::FaceBitSet findLongEdgeFaces(
    const MR::Mesh& mesh, const MR::Mesh& zeroStageMesh, const MR::FaceBitSet& collar,
    const CollarCleanupParams& params )
{
    MR::FaceBitSet longEdgeFaces( collar.size() );
    MR::BitSetParallelFor(
        collar,
        [&]( const MR::FaceId f )
        {
            if ( hasLongEdge( mesh, zeroStageMesh, params, f ) )
                longEdgeFaces.set( f );
        } );
    return longEdgeFaces;
}

bool isNewSpikeEdge(
    const MR::Mesh& mesh, const MR::Mesh& zeroStageMesh, const float maxCos, const MR::UndirectedEdgeId ue )
{
    if ( mesh.dihedralAngleCos( ue ) >= maxCos )
        return false;
    // an edge a refill made is no spike: the refill is laid smooth, and its rim would only be cut and refilled again
    const bool onZeroStage =
        ue < zeroStageMesh.topology.undirectedEdgeSize() && zeroStageMesh.topology.hasEdge( MR::EdgeId( ue ) );
    return onZeroStage && zeroStageMesh.dihedralAngleCos( ue ) >= maxCos;
}

MR::UndirectedEdgeBitSet findCrownEdgeEdges( const MR::MeshTopology& topology, const MR::FaceBitSet& crownFaces )
{
    MR::UndirectedEdgeBitSet crownEdgeEdges( topology.undirectedEdgeSize() );
    for ( const MR::EdgePath& path : RealGingiva::findCrownEdgePaths( topology, crownFaces ) )
        for ( const MR::EdgeId e : path )
            crownEdgeEdges.set( e.undirected() );
    return crownEdgeEdges;
}

MR::FaceBitSet findSpikeFaces(
    const MR::Mesh& mesh, const MR::Mesh& zeroStageMesh, const MR::FaceBitSet& zone, const float spikeAngleDeg,
    const CollarCleanupParams& params )
{
    MR::FaceBitSet spikeFaces( zone.size() );
    if ( spikeAngleDeg <= 0.f )
        return spikeFaces;
    const float maxCos = std::cos( spikeAngleDeg * MR::PI_F / 180.f );
    MR::UndirectedEdgeBitSet innerEdges = MR::getInnerEdges( mesh.topology, zone );
    // the gingiva meets the tooth at a crease, which a tooth tipping sharpens
    if ( params.keepsCrownEdge && params.crownFaces )
        innerEdges -= findCrownEdgeEdges( mesh.topology, *params.crownFaces );
    MR::UndirectedEdgeBitSet spikeEdges( innerEdges.size() );
    MR::BitSetParallelFor(
        innerEdges,
        [&]( const MR::UndirectedEdgeId ue )
        {
            if ( isNewSpikeEdge( mesh, zeroStageMesh, maxCos, ue ) )
                spikeEdges.set( ue );
        } );
    for ( const MR::UndirectedEdgeId ue : spikeEdges )
    {
        spikeFaces.set( mesh.topology.left( ue ) );
        spikeFaces.set( mesh.topology.right( ue ) );
    }
    return spikeFaces;
}

// faces touching a hole would merge it with the cut, and the fill would close it too, as an open patch under a crown
int dropFacesAtHoles( const MR::MeshTopology& topology, MR::FaceBitSet& region )
{
    const size_t countBefore = region.count();
    MR::VertBitSet holeVerts = MR::getIncidentVerts( topology, region );
    for ( const MR::VertId v : holeVerts )
        if ( !topology.isBdVertex( v ) )
            holeVerts.reset( v );
    for ( const MR::FaceId f : region )
    {
        const MR::ThreeVertIds faceVerts = topology.getTriVerts( f );
        if ( holeVerts.test( faceVerts[0] ) || holeVerts.test( faceVerts[1] ) || holeVerts.test( faceVerts[2] ) )
            region.reset( f );
    }
    return int( countBefore - region.count() );
}

bool hasFewerFaces( const MR::FaceBitSet& oneComponent, const MR::FaceBitSet& otherComponent )
{
    return oneComponent.count() < otherComponent.count();
}

// a cut round an untouched island has two rims, and filling each would lay two covers over one another
int closeOverIslands( const MR::Mesh& mesh, const MR::FaceBitSet& collar, MR::FaceBitSet& region )
{
    const size_t countBefore = region.count();
    // only a piece of the collar can be an island, so the components are found there rather than over the whole scan
    const MR::FaceBitSet restOfCollar = collar - region;
    std::vector<MR::FaceBitSet> islands = MR::MeshComponents::getAllComponents( MR::MeshPart( mesh, &restOfCollar ) );
    const MR::FaceBitSet outsideCollar = mesh.topology.getValidFaces() - collar;
    std::erase_if(
        islands,
        [&]( const MR::FaceBitSet& piece )
        {
            return ( MR::getNeighborFaces( mesh.topology, MR::getIncidentEdges( mesh.topology, piece ) ) &
                     outsideCollar )
                .any();
        } );
    // with nothing outside the collar, its largest piece is the mainland the rest are islands of
    if ( outsideCollar.none() && !islands.empty() )
        islands.erase( std::ranges::max_element( islands, &hasFewerFaces ) );
    for ( const MR::FaceBitSet& island : islands )
        region |= island;
    return int( region.count() - countBefore );
}

size_t countFacesOfCutsTouching(
    const MR::FaceBitSet& strip, const std::vector<MR::FaceBitSet>& cuts,
    const std::vector<MR::FaceBitSet>& facesNextToCuts )
{
    size_t faceCount = 0;
    for ( size_t i = 0; i < cuts.size(); ++i )
        if ( strip.intersects( facesNextToCuts[i] ) )
            faceCount += cuts[i].count();
    return faceCount;
}

bool isStripCut(
    const MR::FaceBitSet& strip, const std::vector<MR::FaceBitSet>& cuts,
    const std::vector<MR::FaceBitSet>& facesNextToCuts, const MR::FaceBitSet& facesAlwaysCutAt )
{
    const size_t touchedCutFaceCount = countFacesOfCutsTouching( strip, cuts, facesNextToCuts );
    return touchedCutFaceCount > 0 && ( touchedCutFaceCount >= strip.count() || strip.intersects( facesAlwaysCutAt ) );
}

// a strip between a cut and the zone's edge or another cut is a twisted bridge the fill would keep, unless it outgrows
// the cuts it touches: then it is a narrow stretch of the zone itself
int cutOutThinStrips(
    const MR::Mesh& mesh, const MR::FaceBitSet& zone, const int hops, const MR::FaceBitSet* stripsAlwaysCutAt,
    MR::FaceBitSet& region )
{
    if ( hops <= 0 || region.none() )
        return 0;
    const MR::FaceBitSet facesAlwaysCutAt = stripsAlwaysCutAt
        ? MR::getNeighborFaces(
              mesh.topology, MR::getIncidentEdges( mesh.topology, *stripsAlwaysCutAt & mesh.topology.getValidFaces() ) )
        : MR::FaceBitSet{};
    const size_t countBefore = region.count();
    const MR::FaceBitSet rest = zone - region;
    MR::FaceBitSet opened = rest;
    MR::shrink( mesh.topology, opened, hops );
    MR::expand( mesh.topology, opened, hops );
    const MR::FaceBitSet thin = rest - opened;
    const std::vector<MR::FaceBitSet> cuts = MR::MeshComponents::getAllComponents( MR::MeshPart( mesh, &region ) );
    std::vector<MR::FaceBitSet> facesNextToCuts;
    facesNextToCuts.reserve( cuts.size() );
    for ( const MR::FaceBitSet& cut : cuts )
        facesNextToCuts.push_back( MR::getNeighborFaces( mesh.topology, MR::getIncidentEdges( mesh.topology, cut ) ) );
    for ( const MR::FaceBitSet& strip : MR::MeshComponents::getAllComponents( MR::MeshPart( mesh, &thin ) ) )
        if ( isStripCut( strip, cuts, facesNextToCuts, facesAlwaysCutAt ) )
            region |= strip;
    return int( region.count() - countBefore );
}

// the edges of the crowns a cut is split along: all of them but those the crown edge is let go at
MR::UndirectedEdgeBitSet findKeptCrownEdgeEdges( const MR::MeshTopology& topology, const CollarCleanupParams& params )
{
    if ( !params.keepsCrownEdge || !params.crownFaces )
        return {};
    MR::UndirectedEdgeBitSet keptEdges = findCrownEdgeEdges( topology, *params.crownFaces );
    if ( !params.crownEdgeLooseAt )
        return keptEdges;
    for ( const MR::UndirectedEdgeId ue : keptEdges )
    {
        const MR::FaceId left = topology.left( ue );
        const MR::FaceId otherFace = MR::contains( *params.crownFaces, left ) ? topology.right( ue ) : left;
        if ( MR::contains( *params.crownEdgeLooseAt, otherFace ) )
            keptEdges.reset( ue );
    }
    return keptEdges;
}

std::vector<MR::FaceBitSet> findCuts(
    const MR::Mesh& mesh, const MR::FaceBitSet& region, const CollarCleanupParams& params )
{
    const MR::UndirectedEdgeBitSet keptCrownEdgeEdges = findKeptCrownEdgeEdges( mesh.topology, params );
    return MR::MeshComponents::getAllComponents(
        MR::MeshPart( mesh, &region ), MR::MeshComponents::FaceIncidence::PerEdge,
        keptCrownEdgeEdges.any() ? &keptCrownEdgeEdges : nullptr );
}

// a cut reaching round a kept stretch of the crown edge would take it inside: its faces beside that stretch stay
int keepCrownEdgeOutOfCuts( const MR::Mesh& mesh, MR::FaceBitSet& region, const CollarCleanupParams& params )
{
    const MR::UndirectedEdgeBitSet keptCrownEdgeEdges = findKeptCrownEdgeEdges( mesh.topology, params );
    if ( keptCrownEdgeEdges.none() )
        return 0;
    const size_t countBefore = region.count();
    for ( const MR::FaceBitSet& cut : findCuts( mesh, region, params ) )
        for ( const MR::UndirectedEdgeId ue : keptCrownEdgeEdges )
        {
            const MR::FaceId left = mesh.topology.left( ue );
            const MR::FaceId right = mesh.topology.right( ue );
            if ( MR::contains( cut, left ) && MR::contains( cut, right ) )
                region.reset( MR::contains( *params.crownFaces, left ) ? right : left );
        }
    return int( countBefore - region.count() );
}

// the marking a fill takes: the one the cut had the most faces of
MR::FaceBitSet* findInheritedMarking( const MR::FaceBitSet& cut, const CollarCleanupParams& params )
{
    MR::FaceBitSet* inheritedMarking = nullptr;
    size_t maxMarkedCount = 0;
    for ( MR::FaceBitSet* marking : params.inheritedMarkings )
        if ( const size_t markedCount = ( cut & *marking ).count(); markedCount > maxMarkedCount )
        {
            maxMarkedCount = markedCount;
            inheritedMarking = marking;
        }
    return inheritedMarking;
}

struct NearestHoleEdges
{
    MR::EdgeId mainHoleEdge;
    MR::EdgeId otherHoleEdge;
};

NearestHoleEdges findNearestHoleEdges(
    const MR::Mesh& mesh, const MR::EdgeLoop& mainHole, const MR::EdgeLoop& otherHole )
{
    NearestHoleEdges nearest;
    float minDistanceSq = std::numeric_limits<float>::max();
    for ( const MR::EdgeId mainEdge : mainHole )
    {
        const MR::Vector3f mainCenter = mesh.edgeCenter( mainEdge );
        for ( const MR::EdgeId otherEdge : otherHole )
        {
            const float distanceSq = ( mesh.edgeCenter( otherEdge ) - mainCenter ).lengthSq();
            if ( distanceSq < minDistanceSq )
            {
                minDistanceSq = distanceSq;
                nearest = { mainEdge, otherEdge };
            }
        }
    }
    return nearest;
}

// the holes of one cut bridged into the first, so one fill closes it as a disk; a hole no bridge reaches is returned
std::vector<MR::EdgeId> bridgeHoles(
    MR::Mesh& mesh, const std::vector<MR::EdgeLoop>& holes, MR::FaceBitSet& bridgeFaces, int& bridgeCount )
{
    std::vector<MR::EdgeId> holesToFill{ holes.front().front() };
    for ( size_t holeIndex = 1; holeIndex < holes.size(); ++holeIndex )
    {
        const MR::EdgeLoop mainHole = MR::trackRightBoundaryLoop( mesh.topology, holesToFill.front() );
        const NearestHoleEdges nearest = findNearestHoleEdges( mesh, mainHole, holes[holeIndex] );
        const MR::MakeBridgeResult bridge =
            MR::makeBridge( mesh.topology, nearest.mainHoleEdge, nearest.otherHoleEdge, &bridgeFaces );
        if ( !bridge )
        {
            holesToFill.push_back( holes[holeIndex].front() );
            continue;
        }
        ++bridgeCount;
        holesToFill.front() = bridge.na ? bridge.na : bridge.nb;
    }
    return holesToFill;
}

MR::FaceBitSet findTurnedFaces(
    const MR::Mesh& mesh, const MR::FaceBitSet& patch,
    const std::vector<std::pair<MR::FaceId, MR::Vector3f>>& patchNormalsBefore )
{
    MR::FaceBitSet turned( patch.size() );
    for ( const auto& [f, normalBefore] : patchNormalsBefore )
        if ( isFaceTurned( normalBefore, mesh.dirDblArea( f ) ) )
            turned.set( f );
    return turned;
}

// a fill of a twisted rim can fold when relaxed: the vertices around its turned faces get their split places back
void pullMembrane( MR::Mesh& mesh, const MR::VertBitSet& verts )
{
    if ( verts.none() )
        return;
    RealGingiva::pullMembrane( mesh.topology, mesh.points, verts );
    mesh.invalidateCaches();
}

void layFill(
    MR::Mesh& mesh, const MR::VertBitSet& innerVerts, const int relaxIterations, const CutFillParams& fill,
    const MR::VertBitSet& heldVerts )
{
    if ( fill.followsCurvature )
    {
        // the sharp-boundary pass first gives the smooth one a start that is not crumpled
        MR::positionVertsSmoothlySharpBd( mesh, { .region = &innerVerts } );
        MR::positionVertsSmoothly(
            mesh, innerVerts, MR::EdgeWeights::Cotan, MR::VertexMass::Unit, heldVerts.any() ? &heldVerts : nullptr );
    }
    else if ( fill.harmonic && relaxIterations <= 0 )
        pullMembrane( mesh, innerVerts );
    else
        smoothRegion( mesh, innerVerts, fill.harmonic, relaxIterations );
    mesh.invalidateCaches();
}

int relaxUnlessItFolds(
    MR::Mesh& mesh, const MR::FaceBitSet& patch, const int relaxIterations, const CutFillParams& fill,
    const MR::VertBitSet& heldVerts )
{
    const MR::VertBitSet innerVerts = MR::getInnerVerts( mesh.topology, patch ) - heldVerts;
    MR::HashMap<MR::VertId, MR::Vector3f> unrelaxedPoints;
    for ( const MR::VertId v : innerVerts )
        unrelaxedPoints[v] = mesh.points[v];
    std::vector<std::pair<MR::FaceId, MR::Vector3f>> patchNormalsBefore;
    patchNormalsBefore.reserve( patch.count() );
    for ( const MR::FaceId f : patch )
        patchNormalsBefore.emplace_back( f, mesh.dirDblArea( f ) );
    layFill( mesh, innerVerts, relaxIterations, fill, heldVerts );

    MR::VertBitSet revertedVerts( mesh.topology.vertSize() );
    // a fill bent with the surface turns from the flat triangulation by design, and taking it back digs a pit
    const int revertRounds = fill.followsCurvature ? 0 : cMaxRevertRounds;
    for ( int round = 0; round < revertRounds; ++round )
    {
        const MR::FaceBitSet turned = findTurnedFaces( mesh, patch, patchNormalsBefore );
        MR::VertBitSet verts = MR::getIncidentVerts( mesh.topology, turned );
        MR::expand( mesh.topology, verts, 1 );
        // only the relax moved anything, and only inside the patch
        verts &= innerVerts;
        verts -= revertedVerts;
        if ( turned.none() || verts.none() )
            break;
        for ( const MR::VertId v : verts )
            mesh.points[v] = unrelaxedPoints.at( v );
        revertedVerts |= verts;
    }
    return int( revertedVerts.count() );
}

// splitting a rim edge splits the face behind it, and a face outside the zone and the crowns would lose its half
MR::UndirectedEdgeBitSet collectUnsplittableRimEdges(
    const MR::MeshTopology& topology, const MR::UndirectedEdgeBitSet& rimEdges, const MR::FaceBitSet& zone,
    const MR::FaceBitSet& crownFaces, const MR::FaceBitSet& fills )
{
    const MR::FaceBitSet splittableNeighbours = ( zone | crownFaces | fills ) & topology.getValidFaces();
    MR::UndirectedEdgeBitSet unsplittableEdges = rimEdges;
    unsplittableEdges.resize( topology.undirectedEdgeSize() );
    unsplittableEdges -= MR::getIncidentEdges( topology, splittableNeighbours );
    return unsplittableEdges;
}

// the cut faces were stretched, so the fill covers their stretched area and its faces are what that area takes
int estimateFillSplits(
    const MR::Mesh& mesh, const MR::FaceBitSet& fill, const float edgeLength, const size_t cutFaceCount )
{
    const double equilateralFaceArea = std::sqrt( 3. ) / 4. * double( edgeLength ) * double( edgeLength );
    const double fillFaceCount = edgeLength > 0.f ? mesh.area( fill ) / equilateralFaceArea : 0.;
    // a split adds two faces, so this is about four times what the fill needs
    return int( std::max( 2. * fillFaceCount, 4. * double( cutFaceCount ) ) );
}

bool isMostlyCrown( const MR::FaceBitSet& cut, const CollarCleanupParams& params )
{
    return params.crownFaces && 2 * ( cut & *params.crownFaces ).count() > cut.count();
}

MR::FaceBitSet fillCut(
    MR::Mesh& mesh, const MR::FaceBitSet& cut, const CollarCleanupParams& params, MR::UndirectedEdgeBitSet& rimEdges,
    int& bridgeCount )
{
    MR::FaceBitSet* inheritedMarking = findInheritedMarking( cut, params );
    const bool cutWasMostlyCrown = isMostlyCrown( cut, params );
    MR::FaceBitSet cutFill;
    std::vector<MR::EdgeLoop> holes = MR::delRegionKeepBd( mesh, cut );
    std::erase_if( holes, []( const MR::EdgeLoop& hole ) { return hole.empty(); } );
    for ( const MR::EdgeLoop& hole : holes )
        for ( const MR::EdgeId e : hole )
            rimEdges.autoResizeSet( e.undirected() );
    const std::vector<MR::EdgeId> holesToFill =
        holes.empty() ? std::vector<MR::EdgeId>{} : bridgeHoles( mesh, holes, cutFill, bridgeCount );
    for ( const MR::EdgeId holeEdge : holesToFill )
    {
        MR::FillHoleParams fillParams;
        fillParams.metric = makeFillMetric( mesh, holeEdge, params.fill.metric );
        fillParams.outNewFaces = &cutFill;
        MR::fillHole( mesh, holeEdge, fillParams );
    }
    for ( MR::FaceBitSet* marking : params.inheritedMarkings )
        *marking -= cut;
    if ( params.crownFaces )
        *params.crownFaces -= cut;
    if ( cutWasMostlyCrown && params.crownFaces )
        *params.crownFaces |= cutFill;
    else if ( inheritedMarking )
        *inheritedMarking |= cutFill;
    return cutFill;
}

void leaveCutOpen( MR::Mesh& mesh, const MR::FaceBitSet& cut, const CollarCleanupParams& params )
{
    (void)MR::delRegionKeepBd( mesh, cut );
    for ( MR::FaceBitSet* marking : params.inheritedMarkings )
        *marking -= cut;
    if ( params.crownFaces )
        *params.crownFaces -= cut;
}

// the cuts filled at one edge length, and how many of their faces were cut out
struct FillsOfOneEdgeLength
{
    MR::FaceBitSet fill;
    size_t cutFaceCount = 0;
};

// a later pass fills a crumpled spot, whose long thin triangles split into far more faces than it had
int limitFillSplits( const FillsOfOneEdgeLength& fills, const CollarCleanupParams& params, const int maxEdgeSplits )
{
    if ( params.lastPassCutFaceCount == 0 )
        return maxEdgeSplits;
    // a split adds two faces
    const size_t fillFaceCount = fills.fill.count();
    const size_t splitsToTwiceTheCut =
        2 * fills.cutFaceCount > fillFaceCount ? ( 2 * fills.cutFaceCount - fillFaceCount ) / 2 : 0;
    return std::min( maxEdgeSplits, int( splitsToTwiceTheCut ) );
}

void splitFills(
    MR::Mesh& mesh, FillsOfOneEdgeLength& fills, const float fillEdgeLength, MR::UndirectedEdgeBitSet& rimEdges,
    const MR::UndirectedEdgeBitSet& unsplittableEdges, const CollarCleanupParams& params, MR::FaceBitSet& otherFill )
{
    if ( fills.fill.none() )
        return;
    const int maxEdgeSplits =
        limitFillSplits( fills, params, estimateFillSplits( mesh, fills.fill, fillEdgeLength, fills.cutFaceCount ) );
    // a split of the ring between a crown fill and a gingiva fill halves a face of the other fill
    std::vector<MR::FaceBitSet*> maintainedRegions{ &otherFill };
    if ( params.crownFaces )
        maintainedRegions.push_back( params.crownFaces );
    for ( MR::FaceBitSet* marking : params.inheritedMarkings )
        maintainedRegions.push_back( marking );
    subdividePatch(
        mesh, fills.fill, rimEdges, unsplittableEdges, fillEdgeLength, maxEdgeSplits, maintainedRegions, params.fill );
}

// where a cut was split at the crown edge, the edge runs inside the fill, and a relax would drag the margin along
MR::VertBitSet findCrownEdgeVertsInFill(
    const MR::MeshTopology& topology, const MR::FaceBitSet& fill, const CollarCleanupParams& params )
{
    if ( !params.keepsCrownEdge || !params.crownFaces )
        return {};
    return MR::getIncidentVerts( topology, fill & *params.crownFaces ) &
        MR::getIncidentVerts( topology, fill - *params.crownFaces );
}

void refillRegion(
    MR::Mesh& mesh, const MR::FaceBitSet& region, const MR::FaceBitSet& zone,
    const MR::FaceBitSet& selfIntersectingFaces, const CollarCleanupParams& params, CollarCleanup& cleanup )
{
    FillsOfOneEdgeLength crownFills;
    FillsOfOneEdgeLength collarFills;
    MR::UndirectedEdgeBitSet rimEdges;
    // taken before the fills: a crown fill joins the crown faces, and its rim must not count as theirs
    const MR::FaceBitSet crownFacesBeforeFills = params.crownFaces ? *params.crownFaces : MR::FaceBitSet{};
    // each cut is filled on its own, so a marking reaches only the fill of a cut that had it
    // the crown side of a split cut goes first, so the gingiva side's hole is closed by the ring both share
    std::vector<MR::FaceBitSet> cuts = findCuts( mesh, region, params );
    std::ranges::stable_partition(
        cuts, [&params]( const MR::FaceBitSet& cut ) { return isMostlyCrown( cut, params ); } );
    for ( const MR::FaceBitSet& cut : cuts )
    {
        if ( params.leavesSelfIntersectionCutsOpen && ( cut & selfIntersectingFaces ).any() )
        {
            leaveCutOpen( mesh, cut, params );
            continue;
        }
        FillsOfOneEdgeLength& fills = isMostlyCrown( cut, params ) ? crownFills : collarFills;
        fills.fill |= fillCut( mesh, cut, params, rimEdges, cleanup.bridgedRimCount );
        fills.cutFaceCount += cut.count();
    }
    // the rim is split too: the long edges of a cut are mostly on it, as the edges that bridge a black triangle
    // with the crown edge kept, a crown fill and a gingiva fill share it, and a long edge of it must split too
    const MR::FaceBitSet splittableFills =
        params.keepsCrownEdge ? crownFills.fill | collarFills.fill : MR::FaceBitSet{};
    const MR::UndirectedEdgeBitSet unsplittableEdges = params.fill.splitsRim
        ? collectUnsplittableRimEdges( mesh.topology, rimEdges, zone - region, crownFacesBeforeFills, splittableFills )
        : rimEdges;
    // a fill under a tooth is hidden by it, so it is split no finer than the crown patches were filled
    splitFills(
        mesh, crownFills, std::max( params.crownEdgeLength, params.fill.edgeLength ), rimEdges, unsplittableEdges,
        params, collarFills.fill );
    splitFills( mesh, collarFills, params.fill.edgeLength, rimEdges, unsplittableEdges, params, crownFills.fill );
    cleanup.newFaces = crownFills.fill | collarFills.fill;
    cleanup.crownFillFaceCount = crownFills.fill.count();
    cleanup.relaxRevertedVertCount = relaxUnlessItFolds(
        mesh, cleanup.newFaces, params.relaxIterations, params.fill,
        findCrownEdgeVertsInFill( mesh.topology, cleanup.newFaces, params ) );
}

void keepRegionThroughSplit(
    const MR::MeshTopology& topology, MR::FaceBitSet& region, const MR::EdgeId newEdge, const MR::EdgeId splitEdge )
{
    if ( MR::contains( region, topology.left( splitEdge ) ) )
        region.autoResizeSet( topology.left( newEdge ) );
    if ( MR::contains( region, topology.right( splitEdge ) ) )
        region.autoResizeSet( topology.right( newEdge ) );
}

// only a face whose box meets the fill's can cross it, so the collision is not run over the whole zone
MR::FaceBitSet findFacesNearFill( const MR::Mesh& mesh, const MR::FaceBitSet& faces, const MR::FaceBitSet& fill )
{
    // the fills of one pass lie round many teeth, and one box over them all would take in the whole arch
    std::vector<MR::Box3f> fillBoxes;
    for ( const MR::FaceBitSet& fillPiece : MR::MeshComponents::getAllComponents( MR::MeshPart( mesh, &fill ) ) )
        if ( const MR::Box3f pieceBox = mesh.computeBoundingBox( &fillPiece ); pieceBox.valid() )
            fillBoxes.push_back( pieceBox );
    MR::FaceBitSet nearFaces( faces.size() );
    MR::BitSetParallelFor(
        faces,
        [&]( const MR::FaceId f )
        {
            MR::Box3f faceBox;
            for ( const MR::VertId v : mesh.topology.getTriVerts( f ) )
                faceBox.include( mesh.points[v] );
            if ( std::ranges::any_of(
                     fillBoxes, [&faceBox]( const MR::Box3f& box ) { return faceBox.intersects( box ); } ) )
                nearFaces.set( f );
        } );
    return nearFaces;
}

MR::FaceFace orderedPair( const MR::FaceId oneFace, const MR::FaceId otherFace )
{
    return MR::FaceFace( std::min( oneFace, otherFace ), std::max( oneFace, otherFace ) );
}

} // namespace

MR::Expected<std::vector<MR::FaceFace>> findSelfIntersectingPairs( const MR::Mesh& mesh, const MR::FaceBitSet& faces )
{
    // a tree over these faces alone: the mesh's own would be built over the whole scan, the wall and the base
    MR::FaceMapOrHashMap partToMeshFaceMap;
    MR::PartMapping mapping;
    mapping.tgt2srcFaces = &partToMeshFaceMap;
    const MR::Mesh partMesh = mesh.cloneRegion( faces, false, mapping );
    const auto partPairs = MR::findSelfCollidingTriangles( partMesh );
    if ( !partPairs )
        return MR::unexpected( partPairs.error() );
    MR::FaceMap partToMeshFaces( partMesh.topology.faceSize() );
    partToMeshFaceMap.forEach( [&partToMeshFaces]( const MR::FaceId partFace, const MR::FaceId meshFace )
                               { partToMeshFaces[partFace] = meshFace; } );
    std::vector<MR::FaceFace> pairs;
    pairs.reserve( partPairs->size() );
    for ( const MR::FaceFace& partPair : *partPairs )
        pairs.push_back( orderedPair( partToMeshFaces[partPair.aFace], partToMeshFaces[partPair.bFace] ) );
    std::ranges::sort( pairs );
    return pairs;
}

MR::FaceBitSet facesInPairs( const std::vector<MR::FaceFace>& pairs )
{
    MR::FaceBitSet faces;
    for ( const MR::FaceFace& pair : pairs )
    {
        faces.autoResizeSet( pair.aFace );
        faces.autoResizeSet( pair.bFace );
    }
    return faces;
}

MR::Expected<std::vector<MR::FaceFace>> findNewSelfIntersectingPairs(
    const MR::Mesh& mesh, const MR::FaceBitSet& faces, const std::vector<MR::FaceFace>& zeroStagePairs )
{
    auto pairs = findSelfIntersectingPairs( mesh, faces );
    if ( !pairs )
        return MR::unexpected( pairs.error() );
    // a crossing the scan already had is left as scanned, but its faces may still cross others anew
    std::erase_if(
        *pairs, [&]( const MR::FaceFace& pair ) { return std::ranges::binary_search( zeroStagePairs, pair ); } );
    return pairs;
}

MR::Expected<MR::FaceBitSet> findNewSelfIntersections(
    const MR::Mesh& mesh, const MR::FaceBitSet& faces, const std::vector<MR::FaceFace>& zeroStagePairs )
{
    const auto pairs = findNewSelfIntersectingPairs( mesh, faces, zeroStagePairs );
    if ( !pairs )
        return MR::unexpected( pairs.error() );
    MR::FaceBitSet newSelfIntersections = facesInPairs( *pairs );
    newSelfIntersections.resize( mesh.topology.faceSize() );
    return newSelfIntersections;
}

MR::Expected<std::vector<MR::FaceFace>> findNewCrossingPairsOfFill(
    const MR::Mesh& mesh, const MR::FaceBitSet& faces, const std::vector<MR::FaceFace>& zeroStagePairs,
    const MR::FaceBitSet& fill )
{
    auto pairs = findSelfIntersectingPairs( mesh, findFacesNearFill( mesh, faces, fill ) );
    if ( !pairs )
        return MR::unexpected( pairs.error() );
    const MR::FaceBitSet scanCrossingFaces = facesInPairs( zeroStagePairs );
    std::erase_if(
        *pairs,
        [&]( const MR::FaceFace& pair )
        {
            if ( std::ranges::binary_search( zeroStagePairs, pair ) ||
                 ( !fill.test( pair.aFace ) && !fill.test( pair.bFace ) ) )
                return true;
            // the fold is kept, so a fill laid across it would cross it again however often it is laid anew
            return ( !fill.test( pair.aFace ) && scanCrossingFaces.test( pair.aFace ) ) ||
                ( !fill.test( pair.bFace ) && scanCrossingFaces.test( pair.bFace ) );
        } );
    return pairs;
}

MR::Expected<MR::FaceBitSet> findNewCrossingsOfFill(
    const MR::Mesh& mesh, const MR::FaceBitSet& faces, const std::vector<MR::FaceFace>& zeroStagePairs,
    const MR::FaceBitSet& fill )
{
    const auto pairs = findNewCrossingPairsOfFill( mesh, faces, zeroStagePairs, fill );
    if ( !pairs )
        return MR::unexpected( pairs.error() );
    MR::FaceBitSet crossings = facesInPairs( *pairs );
    crossings.resize( mesh.topology.faceSize() );
    return crossings;
}

float longestEdge( const MR::Mesh& mesh, const MR::FaceBitSet& faces )
{
    float longest = 0.f;
    for ( const MR::UndirectedEdgeId ue : MR::getIncidentEdges( mesh.topology, faces ) )
        longest = std::max( longest, mesh.edgeLength( ue ) );
    return longest;
}

float longestInnerEdge( const MR::Mesh& mesh, const MR::FaceBitSet& faces )
{
    float longest = 0.f;
    for ( const MR::UndirectedEdgeId ue : MR::getInnerEdges( mesh.topology, faces ) )
        longest = std::max( longest, mesh.edgeLength( ue ) );
    return longest;
}

MR::Expected<CollarCleanup> cleanUpCollar(
    MR::Mesh& mesh, const MR::Mesh& zeroStageMesh, const MR::FaceBitSet& zone,
    const MR::FaceBitSet& selfIntersectingFaces, const CollarCleanupParams& params )
{
    CollarCleanup cleanup;
    const MR::FaceBitSet liveCollar = zone & mesh.topology.getValidFaces();
    if ( params.measuresLongestEdge )
        cleanup.longestEdgeBefore = longestEdge( mesh, liveCollar );
    cleanup.longestEdgeAfter = cleanup.longestEdgeBefore;
    MR::FaceBitSet longEdgeRegion( mesh.topology.faceSize() );
    if ( params.refillLongEdges && params.longEdgeFactor > 0.f )
    {
        longEdgeRegion = findLongEdgeFaces( mesh, zeroStageMesh, liveCollar, params );
        cleanup.longEdgeFaceCount = int( longEdgeRegion.count() );
    }
    const MR::FaceBitSet zoneSelfIntersections = selfIntersectingFaces & liveCollar;
    cleanup.selfIntersectingFaceCount = int( zoneSelfIntersections.count() );
    const MR::FaceBitSet spikeFaces = findSpikeFaces( mesh, zeroStageMesh, liveCollar, params.spikeAngleDeg, params );
    cleanup.spikeFaceCount = int( spikeFaces.count() );
    const MR::FaceBitSet outerFaces = params.outerFaces ? *params.outerFaces : MR::FaceBitSet{};
    MR::FaceBitSet crossingRegion = ( zoneSelfIntersections | spikeFaces ) - outerFaces;
    if ( longEdgeRegion.none() && crossingRegion.none() )
        return cleanup;

    MR::expand( mesh.topology, longEdgeRegion, std::max( params.expandHops, 0 ) );
    MR::expand( mesh.topology, crossingRegion, std::max( params.expandHops, 0 ) );
    // what only a crossing or a spike reached of the outer surface stays: the faces behind it are cut instead
    const MR::FaceBitSet uncuttableFaces = outerFaces - longEdgeRegion;
    MR::FaceBitSet region = longEdgeRegion | ( crossingRegion - uncuttableFaces );
    const MR::FaceBitSet cuttableFaces = params.keptFaces ? liveCollar - *params.keptFaces : liveCollar;
    region &= cuttableFaces;
    cleanup.stripFaceCount = cutOutThinStrips( mesh, liveCollar, params.stripHops, params.stripsAlwaysCutAt, region );
    region -= uncuttableFaces;
    // an island goes whatever it holds: a fold or a spike inside a cut is better gone than kept
    cleanup.islandFaceCount = closeOverIslands( mesh, liveCollar, region );
    region &= cuttableFaces;
    if ( region.none() )
        return cleanup;
    cleanup.droppedAtHolesFaceCount = dropFacesAtHoles( mesh.topology, region );
    cleanup.keptAtCrownEdgeFaceCount = keepCrownEdgeOutOfCuts( mesh, region, params );
    if ( region.none() )
        return cleanup;
    if ( params.lastPassCutFaceCount > 0 && region.count() > params.lastPassCutFaceCount )
    {
        cleanup.givenUpCutFaceCount = region.count();
        return cleanup;
    }
    cleanup.removedFaces = region;
    refillRegion( mesh, region, liveCollar, zoneSelfIntersections, params, cleanup );
    // none of the cut, the fill and the split drops the cached trees of the mesh
    mesh.invalidateCaches();
    if ( params.measuresLongestEdge )
        cleanup.longestEdgeAfter = longestEdge( mesh, ( liveCollar - region ) | cleanup.newFaces );
    return cleanup;
}

void subdividePatch(
    MR::Mesh& mesh, MR::FaceBitSet& patch, MR::UndirectedEdgeBitSet& rimEdges,
    const MR::UndirectedEdgeBitSet& unsplittableEdges, const float maxEdgeLen, const int maxEdgeSplits,
    const std::vector<MR::FaceBitSet*>& maintainedRegions, const CutFillParams& fill )
{
    if ( maxEdgeLen <= 0.f )
        return;
    MR::SubdivideSettings subdivideSettings;
    subdivideSettings.maxEdgeLen = maxEdgeLen;
    subdivideSettings.maxEdgeSplits = maxEdgeSplits;
    // a flip may fold a fill across a twisted hole over itself, so it is allowed only where the patch is flat
    subdivideSettings.maxDeviationAfterFlip = fill.flipDeviationFactor * maxEdgeLen;
    subdivideSettings.maxAngleChangeAfterFlip = fill.flipAngleDeg * MR::PI_F / 180.f;
    subdivideSettings.region = &patch;
    subdivideSettings.notFlippable = &rimEdges;
    subdivideSettings.beforeEdgeSplit = [&unsplittableEdges]( const MR::EdgeId e )
    {
        return !unsplittableEdges.test( e.undirected() );
    };
    // the halves of a split face keep each marking it had, as MeshLib keeps the one maintainRegion it takes
    subdivideSettings.onEdgeSplit = [&]( const MR::EdgeId newEdge, const MR::EdgeId splitEdge )
    {
        for ( MR::FaceBitSet* maintainedRegion : maintainedRegions )
            keepRegionThroughSplit( mesh.topology, *maintainedRegion, newEdge, splitEdge );
    };
    MR::subdivideMesh( mesh, subdivideSettings );
}

} // namespace RealGingiva
