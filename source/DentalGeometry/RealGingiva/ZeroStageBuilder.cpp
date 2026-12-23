#include "ZeroStageBuilder.h"

#include "BlackTriangleSaddle.h"
#include "CollarCleanup.h"
#include "CrossingCleanup.h"
#include "MarginCorrection.h"
#include "ToothSockets.h"
#include "ZeroStageRepair.h"
#include "ZeroStageTopology.h"

#include "DentalGeometry/GingivaGeneration.h"

#include "DataModel/Arch.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/RealGingiva.h"
#include "DataModel/ToothStagesUtils.h"

#include "Geometry/ArchFormApproximation.h"
#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRContoursCut.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFillContours2D.h"
#include "MRMesh/MRHoleFillPlan.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshDelone.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshFixer.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRMeshTrimWithPlane.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRPlane3.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace
{

// a longer extra piece of the trimline is a line that really falls apart, and fails the build
constexpr size_t cMaxStrayArcKeyPoints = 3;

size_t countMarginVertsOf(
    const MR::MeshTopology& topology, const MR::FaceBitSet& faces, const MR::VertBitSet& allMarginVerts )
{
    return ( MR::getIncidentVerts( topology, faces ) & allMarginVerts ).count();
}

std::vector<MR::MeshTriPoint> toMeshTriPoints( const MR::MeshTopology& topology, const std::vector<MR::VertId>& verts )
{
    std::vector<MR::MeshTriPoint> points;
    points.reserve( verts.size() );
    for ( const MR::VertId v : verts )
        points.emplace_back( topology, v );
    return points;
}

MR::Expected<void> checkCutDoesNotCrossItself( const MR::CutMeshResult& cut )
{
    if ( cut.fbsWithContourIntersections.any() )
        return MR::unexpected(
            fmt::format(
                "The trimline crosses itself over {} faces of the surface", cut.fbsWithContourIntersections.count() ) );
    return {};
}

MR::FaceBitSet findPieceWithMostMarginVerts(
    const MR::Mesh& mesh, const MR::UndirectedEdgeBitSet& cutEdges, const MR::VertBitSet& allMarginVerts,
    size_t& keptMarginVerts )
{
    MR::FaceBitSet keptFaces;
    keptMarginVerts = 0;
    for ( MR::FaceBitSet& piece :
          MR::MeshComponents::getAllComponents( mesh, MR::MeshComponents::FaceIncidence::PerEdge, &cutEdges ) )
    {
        const size_t pieceMarginVerts = countMarginVertsOf( mesh.topology, piece, allMarginVerts );
        if ( pieceMarginVerts <= keptMarginVerts )
            continue;
        keptMarginVerts = pieceMarginVerts;
        keptFaces = std::move( piece );
    }
    return keptFaces;
}

// Of the pieces the cut parts the surface into, keeps the one the crowns sit on: the most margin vertices.
MR::Expected<void> keepPieceWithMostMarginVerts(
    MR::Mesh& mesh, const MR::UndirectedEdgeBitSet& cutEdges, const MR::VertBitSet& allMarginVerts )
{
    size_t keptMarginVerts = 0;
    const MR::FaceBitSet keptFaces = findPieceWithMostMarginVerts( mesh, cutEdges, allMarginVerts, keptMarginVerts );
    if ( keptMarginVerts == 0 )
        return MR::unexpected( "No piece of the cut surface holds a crown margin" );
    Logs::info(
        "Zero stage gingiva: the cut keeps {} faces holding {} of {} margin verts", keptFaces.count(), keptMarginVerts,
        allMarginVerts.count() );
    mesh.deleteFaces( mesh.topology.getValidFaces() - keptFaces );
    return {};
}

// cutMesh lays new edges exactly on the line, so the wall grows from the line itself and not from the edges near it.
MR::Expected<void> cutAtTrimline(
    MR::Mesh& mesh, const std::vector<MR::VertId>& trimlineKeyVerts, const MR::VertBitSet& allMarginVerts,
    MR::FaceMap& new2OldFaces )
{
    auto maybeContour = MR::surfaceLineToClosedMeshContour( mesh, toMeshTriPoints( mesh.topology, trimlineKeyVerts ) );
    if ( !maybeContour )
        return MR::unexpected(
            fmt::format( "Failed to lay the trimline out on the gingiva surface: {}", maybeContour.error() ) );
    if ( maybeContour->intersections.empty() )
        return MR::unexpected( "The trimline came out as an empty contour on the gingiva surface" );

    MR::CutMeshParameters cutParams;
    cutParams.new2OldMap = &new2OldFaces;
    const MR::CutMeshResult cut = MR::cutMesh( mesh, { *maybeContour }, cutParams );
    if ( auto notCrossing = checkCutDoesNotCrossItself( cut ); !notCrossing )
        return notCrossing;
    if ( cut.resultCut.size() != 1 || cut.resultCut.front().empty() )
        return MR::unexpected(
            fmt::format( "The trimline cut the surface along {} contours instead of one", cut.resultCut.size() ) );

    MR::UndirectedEdgeBitSet cutEdges( mesh.topology.undirectedEdgeSize() );
    for ( const MR::EdgeId e : cut.resultCut.front() )
        cutEdges.set( e.undirected() );

    const MR::FaceId leftSeed = mesh.topology.left( cut.resultCut.front().front() );
    const MR::FaceId rightSeed = mesh.topology.right( cut.resultCut.front().front() );
    if ( !leftSeed || !rightSeed )
        return MR::unexpected( "The trimline runs along the boundary of the gingiva surface" );
    // a handle of the scan lets the line go round without parting the surface
    const MR::FaceBitSet leftSide =
        MR::MeshComponents::getComponent( mesh, leftSeed, MR::MeshComponents::FaceIncidence::PerEdge, &cutEdges );
    if ( leftSide.test( rightSeed ) )
        return MR::unexpected( "The trimline does not part the gingiva surface in two" );
    return keepPieceWithMostMarginVerts( mesh, cutEdges, allMarginVerts );
}

// The drop behind a terminal tooth leaves a ragged edge where the scan is at its noisiest; crown rings stay put.
void smoothTerminalSeams(
    MR::Mesh& mesh, const MR::VertBitSet& openedVerts, const MR::VertBitSet& allMarginVerts,
    const RealGingiva::TerminalSeamParams& params )
{
    if ( params.smoothHops <= 0 )
        return;
    MR::VertBitSet seamBand = openedVerts & mesh.topology.getValidVerts();
    MR::expand( mesh.topology, seamBand, params.smoothHops );
    seamBand -= allMarginVerts;
    seamBand -= mesh.topology.findBdVerts();
    RealGingiva::smoothRegion( mesh, seamBand, true, params.relaxIterations );
    Logs::info( "Zero stage gingiva: {} vertices smoothed across the terminal seams", seamBand.count() );
}

// caps.size() when the point is behind none of them
size_t findCapThePointIsBehind( const std::vector<RealGingiva::TerminalCap>& caps, const MR::Vector3f& point )
{
    for ( size_t i = 0; i < caps.size(); ++i )
        if ( RealGingiva::isBehindTerminalTooth( caps[i], point ) )
            return i;
    return caps.size();
}

bool isBehindAnyTerminalTooth( const std::vector<RealGingiva::TerminalCap>& caps, const MR::Vector3f& point )
{
    return findCapThePointIsBehind( caps, point ) < caps.size();
}

bool loopTouchesAnyOf( const MR::MeshTopology& topology, const MR::EdgeLoop& loop, const MR::VertBitSet& verts )
{
    return std::ranges::any_of( loop, [&]( const MR::EdgeId e ) { return verts.test( topology.org( e ) ); } );
}

// The vertices of the loops of the scan's edge no crown ring runs through: its rim and its own holes.
MR::VertBitSet collectRimVerts( const MR::MeshTopology& topology, const MR::VertBitSet& allMarginVerts )
{
    MR::VertBitSet rimVerts( topology.vertSize() );
    for ( const MR::EdgeLoop& loop : MR::findRightBoundary( topology ) )
        if ( !loopTouchesAnyOf( topology, loop, allMarginVerts ) )
            for ( const MR::EdgeId e : loop )
                rimVerts.set( topology.org( e ) );
    return rimVerts;
}

// a face behind two caps goes with the first of them
std::vector<MR::FaceBitSet> findFacesBehindEachCap(
    const MR::Mesh& mesh, const std::vector<RealGingiva::TerminalCap>& caps )
{
    std::vector<MR::FaceBitSet> facesBehindCaps( caps.size(), MR::FaceBitSet( mesh.topology.faceSize() ) );
    MR::BitSetParallelFor(
        mesh.topology.getValidFaces(),
        [&]( const MR::FaceId f )
        {
            const size_t capIndex = findCapThePointIsBehind( caps, mesh.triCenter( f ) );
            if ( capIndex < caps.size() )
                facesBehindCaps[capIndex].set( f );
        } );
    return facesBehindCaps;
}

bool isWithinReachOf( const MR::Mesh& mesh, const MR::VertBitSet& verts, const RealGingiva::TerminalCap& cap )
{
    const float reachSq = cap.reach * cap.reach;
    for ( const MR::VertId v : verts )
        if ( ( mesh.points[v] - cap.ringCenter ).lengthSq() >= reachSq )
            return false;
    return true;
}

// caps.size() when no cap both touches the part with its drop and holds all of it within its reach
size_t findCapDroppingPart(
    const MR::Mesh& mesh, const std::vector<RealGingiva::TerminalCap>& caps,
    const std::vector<MR::VertBitSet>& droppedFaceVertsOfCaps, const MR::FaceBitSet& part )
{
    const MR::VertBitSet partVerts = MR::getIncidentVerts( mesh.topology, part );
    for ( size_t i = 0; i < caps.size(); ++i )
        if ( droppedFaceVertsOfCaps[i].intersects( partVerts ) && isWithinReachOf( mesh, partVerts, caps[i] ) )
            return i;
    return caps.size();
}

// Of what the drop leaves of each piece the scan was in before it, every part but the largest.
std::vector<MR::FaceBitSet> findPartsCutOff(
    const MR::Mesh& mesh, const MR::FaceBitSet& keptFaces, const MR::Face2RegionMap& pieceOfFace, const int pieceCount )
{
    const auto [partOfFace, partCount] = MR::MeshComponents::getAllComponentsMap( { mesh, &keptFaces } );
    std::vector<size_t> partFaceCounts( size_t( partCount ), 0 );
    std::vector<int> pieceOfPart( size_t( partCount ), -1 );
    for ( const MR::FaceId f : keptFaces )
    {
        const int part = partOfFace[f];
        ++partFaceCounts[part];
        pieceOfPart[part] = pieceOfFace[f];
    }
    std::vector<int> largestPartOfPiece( size_t( pieceCount ), -1 );
    for ( int part = 0; part < partCount; ++part )
    {
        int& largestPart = largestPartOfPiece[pieceOfPart[part]];
        if ( largestPart < 0 || partFaceCounts[part] > partFaceCounts[largestPart] )
            largestPart = part;
    }

    std::vector<MR::FaceBitSet> partsCutOff;
    std::vector<int> indexOfPartCutOff( size_t( partCount ), -1 );
    for ( int part = 0; part < partCount; ++part )
    {
        if ( largestPartOfPiece[pieceOfPart[part]] == part )
            continue;
        indexOfPartCutOff[part] = int( partsCutOff.size() );
        partsCutOff.emplace_back( mesh.topology.faceSize() );
    }
    for ( const MR::FaceId f : keptFaces )
        if ( const int index = indexOfPartCutOff[partOfFace[f]]; index >= 0 )
            partsCutOff[index].set( f );
    return partsCutOff;
}

// a loose sliver by the ring goes with the drop; a large loose piece, as a horseshoe's lingual side, stays
void addSliversCutLoose(
    const MR::Mesh& mesh, const std::vector<RealGingiva::TerminalCap>& caps, const MR::Face2RegionMap& pieceOfFace,
    const int pieceCount, std::vector<MR::FaceBitSet>& facesBehindCaps )
{
    MR::FaceBitSet droppedFaces( mesh.topology.faceSize() );
    std::vector<MR::VertBitSet> droppedFaceVertsOfCaps;
    for ( const MR::FaceBitSet& facesBehindCap : facesBehindCaps )
    {
        droppedFaces |= facesBehindCap;
        droppedFaceVertsOfCaps.push_back( MR::getIncidentVerts( mesh.topology, facesBehindCap ) );
    }
    const MR::FaceBitSet keptFaces = mesh.topology.getValidFaces() - droppedFaces;

    size_t sliverFaceCount = 0;
    for ( const MR::FaceBitSet& part : findPartsCutOff( mesh, keptFaces, pieceOfFace, pieceCount ) )
    {
        const size_t capIndex = findCapDroppingPart( mesh, caps, droppedFaceVertsOfCaps, part );
        if ( capIndex == caps.size() )
            continue;
        facesBehindCaps[capIndex] |= part;
        sliverFaceCount += part.count();
    }
    if ( sliverFaceCount > 0 )
        Logs::info(
            "Zero stage gingiva: {} faces the drop behind the terminal teeth cut loose go too", sliverFaceCount );
}

struct DroppedScan
{
    RealGingiva::ScanOpening opening; // left on the edge of the dropped scan, crown rings included
    std::vector<MR::VertBitSet> openedVertsOfCaps; // the part of opening.verts each cap's own drop left, by cap
};

DroppedScan dropScanBehindTerminalTeeth(
    MR::Mesh& mesh, const std::vector<RealGingiva::TerminalCap>& caps, const MR::VertBitSet& allMarginVerts )
{
    std::vector<MR::FaceBitSet> facesBehindCaps = findFacesBehindEachCap( mesh, caps );
    const auto [pieceOfFace, pieceCount] = MR::MeshComponents::getAllComponentsMap( mesh );
    addSliversCutLoose( mesh, caps, pieceOfFace, pieceCount, facesBehindCaps );
    MR::FaceBitSet droppedFaces( mesh.topology.faceSize() );
    std::vector<MR::VertBitSet> droppedFaceVertsOfCaps;
    for ( const MR::FaceBitSet& facesBehindCap : facesBehindCaps )
    {
        droppedFaces |= facesBehindCap;
        droppedFaceVertsOfCaps.push_back( MR::getIncidentVerts( mesh.topology, facesBehindCap ) );
    }
    const MR::VertBitSet rimVerts = collectRimVerts( mesh.topology, allMarginVerts );
    mesh.deleteFaces( droppedFaces );
    Logs::info(
        "Zero stage gingiva: {} faces of the scan behind {} terminal teeth dropped", droppedFaces.count(),
        caps.size() );

    const MR::VertBitSet& validVerts = mesh.topology.getValidVerts();
    DroppedScan dropped{ .opening = { .verts = MR::VertBitSet( mesh.topology.vertSize() ) } };
    for ( const MR::VertBitSet& droppedFaceVerts : droppedFaceVertsOfCaps )
    {
        dropped.openedVertsOfCaps.push_back( droppedFaceVerts & validVerts );
        dropped.opening.verts |= dropped.openedVertsOfCaps.back();
    }
    dropped.opening.cutRimVerts = dropped.opening.verts & rimVerts;
    return dropped;
}

// A run of key points the drop behind the terminal teeth left standing, and where the line enters the drop at its ends.
struct TrimlineArc
{
    std::vector<MR::VertId> keyVerts;
    MR::Vector3f startDropEntry; // on the line from the dropped key point before the run
    MR::Vector3f finishDropEntry; // on the line to the dropped key point after the run
};

// samples of the line between a standing key point and a dropped one, looking for where it enters the drop
constexpr int cDropEntrySamples = 64;

// The standing point itself when the line never enters the drop: a key point the cleanup deleted, say.
MR::Vector3f findDropEntry(
    const MR::Mesh& mesh, const std::vector<RealGingiva::TerminalCap>& caps, const MR::VertId standingVert,
    const MR::VertId droppedVert )
{
    const MR::Vector3f& standingPoint = mesh.points[standingVert];
    const MR::Vector3f& droppedPoint = mesh.points[droppedVert];
    std::optional<MR::Vector3f> dropEntry;
    for ( int sample = 1; sample <= cDropEntrySamples && !dropEntry; ++sample )
    {
        const MR::Vector3f linePoint =
            MR::lerp( standingPoint, droppedPoint, float( sample ) / float( cDropEntrySamples ) );
        if ( isBehindAnyTerminalTooth( caps, linePoint ) )
            dropEntry = linePoint;
    }
    return dropEntry.value_or( standingPoint );
}

std::vector<TrimlineArc> splitTrimlineIntoArcs(
    const MR::Mesh& mesh, const std::vector<MR::VertId>& keyVerts, const std::vector<RealGingiva::TerminalCap>& caps )
{
    const size_t keyCount = keyVerts.size();
    std::vector<bool> standing( keyCount );
    for ( size_t i = 0; i < keyCount; ++i )
    {
        const MR::VertId v = keyVerts[i];
        standing[i] = mesh.topology.hasVert( v ) && !isBehindAnyTerminalTooth( caps, mesh.points[v] );
    }

    std::vector<TrimlineArc> arcs;
    for ( size_t i = 0; i < keyCount; ++i )
    {
        const size_t droppedBefore = ( i + keyCount - 1 ) % keyCount;
        if ( !standing[i] || standing[droppedBefore] )
            continue;
        TrimlineArc& arc = arcs.emplace_back();
        size_t droppedAfter = i;
        for ( ; standing[droppedAfter]; droppedAfter = ( droppedAfter + 1 ) % keyCount )
            arc.keyVerts.push_back( keyVerts[droppedAfter] );
        arc.startDropEntry = findDropEntry( mesh, caps, keyVerts[i], keyVerts[droppedBefore] );
        arc.finishDropEntry = findDropEntry( mesh, caps, arc.keyVerts.back(), keyVerts[droppedAfter] );
    }
    return arcs;
}

bool hasMoreKeyPoints( const TrimlineArc& oneArc, const TrimlineArc& otherArc )
{
    return oneArc.keyVerts.size() > otherArc.keyVerts.size();
}

// A line along a ragged scan edge can wander back in front of a cap between dropped stretches, for a few points.
void dropStrayArcs( std::vector<TrimlineArc>& arcs, const size_t capCount )
{
    if ( arcs.size() <= capCount )
        return;
    std::ranges::stable_sort( arcs, &hasMoreKeyPoints );
    size_t droppedArcCount = 0;
    size_t droppedKeyPointCount = 0;
    while ( arcs.size() > capCount && arcs.back().keyVerts.size() <= cMaxStrayArcKeyPoints )
    {
        droppedKeyPointCount += arcs.back().keyVerts.size();
        ++droppedArcCount;
        arcs.pop_back();
    }
    if ( droppedArcCount > 0 )
        Logs::warn(
            "Zero stage gingiva: {} stray pieces of the trimline with {} points, standing between dropped stretches "
            "behind the terminal teeth, are dropped",
            droppedArcCount, droppedKeyPointCount );
}

// cutMesh leaves out the first and the last edge of an open path, so the arc would stop one edge short of the boundary.
MR::Expected<void> addArcEndEdges(
    const MR::MeshTopology& topology, const MR::EdgePath& cutPath, const std::vector<MR::VertId>& arcEnds,
    MR::UndirectedEdgeBitSet& cutEdges )
{
    for ( const MR::VertId looseEnd : { topology.org( cutPath.front() ), topology.dest( cutPath.back() ) } )
    {
        if ( std::ranges::find( arcEnds, looseEnd ) != arcEnds.end() )
            continue;
        MR::EdgeId closingEdge;
        for ( const MR::VertId arcEnd : arcEnds )
            if ( !closingEdge )
                closingEdge = topology.findEdge( looseEnd, arcEnd );
        if ( !closingEdge )
            return MR::unexpected( "A trimline arc stops short of the edge of the dropped scan" );
        cutEdges.autoResizeSet( closingEdge.undirected() );
    }
    return {};
}

// Each arc carried on to the edge of what was dropped where the line enters the drop, so that it cuts right across.
MR::Expected<MR::OneMeshContours> layOutArcs(
    const MR::Mesh& mesh, std::vector<TrimlineArc>& trimlineArcs, const MR::VertBitSet& arcEndCandidates,
    std::vector<MR::VertId>& arcEnds )
{
    MR::OneMeshContours contours;
    for ( TrimlineArc& trimlineArc : trimlineArcs )
    {
        std::vector<MR::VertId>& arc = trimlineArc.keyVerts;
        const MR::VertId startEnd = GeometryUtils::getNearest( mesh, trimlineArc.startDropEntry, arcEndCandidates );
        const MR::VertId finishEnd = GeometryUtils::getNearest( mesh, trimlineArc.finishDropEntry, arcEndCandidates );
        if ( !startEnd || !finishEnd )
            return MR::unexpected( "The trimline finds no edge of the dropped scan to end at" );
        if ( arc.front() != startEnd )
            arc.insert( arc.begin(), startEnd );
        if ( arc.back() != finishEnd )
            arc.push_back( finishEnd );
        arcEnds.push_back( startEnd );
        arcEnds.push_back( finishEnd );

        auto maybeContour = MR::surfaceLineToMeshContour( mesh, toMeshTriPoints( mesh.topology, arc ) );
        if ( !maybeContour )
            return MR::unexpected(
                fmt::format( "Failed to lay a trimline arc out on the gingiva surface: {}", maybeContour.error() ) );
        contours.push_back( std::move( *maybeContour ) );
    }
    return contours;
}

// Cuts along the arcs and keeps the piece holding the most margin vertices.
MR::Expected<void> cutAlongArcs(
    MR::Mesh& mesh, const std::vector<MR::VertId>& keyVerts, const std::vector<RealGingiva::TerminalCap>& caps,
    const MR::VertBitSet& openedVerts, const MR::VertBitSet& allMarginVerts, MR::FaceMap& new2OldFaces )
{
    std::vector<TrimlineArc> arcs = splitTrimlineIntoArcs( mesh, keyVerts, caps );
    dropStrayArcs( arcs, caps.size() );
    if ( arcs.size() != caps.size() )
        return MR::unexpected(
            fmt::format(
                "The trimline falls into {} pieces once the scan behind {} terminal teeth is dropped", arcs.size(),
                caps.size() ) );

    // the crown rings the drop touched are inside the filled patches by now, and an arc ending there cuts nothing off
    const MR::VertBitSet arcEndCandidates = openedVerts & mesh.topology.findBdVerts();
    std::vector<MR::VertId> arcEnds;
    auto contours = layOutArcs( mesh, arcs, arcEndCandidates, arcEnds );
    if ( !contours )
        return MR::unexpected( contours.error() );

    MR::CutMeshParameters cutParams;
    cutParams.new2OldMap = &new2OldFaces;
    const MR::CutMeshResult cut = MR::cutMesh( mesh, *contours, cutParams );
    if ( auto notCrossing = checkCutDoesNotCrossItself( cut ); !notCrossing )
        return notCrossing;

    MR::UndirectedEdgeBitSet cutEdges( mesh.topology.undirectedEdgeSize() );
    for ( const MR::EdgePath& cutPath : cut.resultCut )
    {
        if ( cutPath.empty() )
            continue;
        for ( const MR::EdgeId e : cutPath )
            cutEdges.set( e.undirected() );
        if ( auto closed = addArcEndEdges( mesh.topology, cutPath, arcEnds, cutEdges ); !closed )
            return MR::unexpected( closed.error() );
    }

    return keepPieceWithMostMarginVerts( mesh, cutEdges, allMarginVerts );
}

using RealGingiva::cNoTooth;
using RealGingiva::cSeveralTeeth;
using RealGingiva::labelRingVerts;
using RealGingiva::RingLabels;

// Where a crown hole passes from the ring of one tooth to the next: the black triangle between two touching crowns.
struct BlackTriangleGap
{
    int firstTooth = cNoTooth;
    int secondTooth = cNoTooth;
    MR::EdgeId leavingFirst; // the hole edge out of the last vertex on the first ring
    std::vector<MR::VertId> between; // what of the hole lies between the two rings
};

std::vector<BlackTriangleGap> findBlackTriangleGaps(
    const MR::MeshTopology& topology, const MR::EdgeLoop& hole, const RingLabels& labels )
{
    std::vector<size_t> onOneRing;
    for ( size_t i = 0; i < hole.size(); ++i )
        if ( labels.toothOf( topology.org( hole[i] ) ) >= 0 )
            onOneRing.push_back( i );

    std::vector<BlackTriangleGap> gaps;
    const size_t holeSize = hole.size();
    for ( size_t k = 0; k < onOneRing.size(); ++k )
    {
        const size_t from = onOneRing[k];
        const size_t to = onOneRing[( k + 1 ) % onOneRing.size()];
        const int fromTooth = labels.toothOf( topology.org( hole[from] ) );
        const int toTooth = labels.toothOf( topology.org( hole[to] ) );
        if ( fromTooth == toTooth )
            continue;
        BlackTriangleGap& gap = gaps.emplace_back();
        gap.firstTooth = fromTooth;
        gap.secondTooth = toTooth;
        gap.leavingFirst = hole[from];
        for ( size_t i = ( from + 1 ) % holeSize; i != to; i = ( i + 1 ) % holeSize )
            gap.between.push_back( topology.org( hole[i] ) );
    }
    return gaps;
}

MR::Vector3f gapPoint( const MR::Mesh& mesh, const BlackTriangleGap& gap )
{
    if ( !gap.between.empty() )
        return mesh.points[gap.between[gap.between.size() / 2]];
    return mesh.edgeCenter( gap.leavingFirst.undirected() );
}

// The black triangles of every hole but those along the opening, one list per hole.
std::vector<std::vector<BlackTriangleGap>> collectBlackTriangleGaps(
    const MR::MeshTopology& topology, const RingLabels& labels, const RealGingiva::ScanOpening& opening )
{
    std::vector<std::vector<BlackTriangleGap>> gapsPerHole;
    for ( const MR::EdgeLoop& hole : RealGingiva::findHolesOffTheOpening( topology, opening ) )
    {
        std::vector<BlackTriangleGap> gaps = findBlackTriangleGaps( topology, hole, labels );
        if ( !gaps.empty() )
            gapsPerHole.push_back( std::move( gaps ) );
    }
    return gapsPerHole;
}

std::vector<MR::Vector3f> findBlackTrianglePoints(
    const MR::Mesh& mesh, const std::vector<std::vector<BlackTriangleGap>>& gapsPerHole )
{
    std::vector<MR::Vector3f> points;
    for ( const std::vector<BlackTriangleGap>& gaps : gapsPerHole )
        for ( const BlackTriangleGap& gap : gaps )
            points.push_back( gapPoint( mesh, gap ) );
    return points;
}

MR::FaceBitSet facesNearPoints( const MR::Mesh& mesh, const std::vector<MR::Vector3f>& points, const float radius )
{
    MR::FaceBitSet nearFaces( mesh.topology.faceSize() );
    if ( points.empty() || radius <= 0.f )
        return nearFaces;
    const float radiusSq = radius * radius;
    MR::BitSetParallelFor(
        mesh.topology.getValidFaces(),
        [&]( const MR::FaceId f )
        {
            const MR::Vector3f faceCenter = mesh.triCenter( f );
            if ( std::ranges::any_of(
                     points,
                     [&]( const MR::Vector3f& point ) { return ( faceCenter - point ).lengthSq() < radiusSq; } ) )
                nearFaces.set( f );
        } );
    return nearFaces;
}

size_t countSpikeTips( const MR::Mesh& mesh, const float minSumAngle, const MR::VertBitSet& region )
{
    return mesh.findSpikeVertices( minSumAngle, &region ).value_or( MR::VertBitSet{} ).count();
}

// Only vertices move, and the scan's edges, the crown rings among them, are never taken for a tip.
void removeScanSpikes( MR::Mesh& mesh, const MR::FaceBitSet& nearGaps, const RealGingiva::SpikeRemovalParams& params )
{
    if ( !params.enabled || params.iterations <= 0 )
        return;
    const MR::VertBitSet region =
        params.everywhere ? mesh.topology.getValidVerts() : MR::getIncidentVerts( mesh.topology, nearGaps );
    if ( region.none() )
        return;
    const float minSumAngle = std::clamp( params.minSumAngleDeg, 0.f, 360.f ) * MR::PI_F / 180.f;
    const bool logTips = Logs::isLevelEnabled( spdlog::level::level_enum::debug );
    const size_t tipsBefore = logTips ? countSpikeTips( mesh, minSumAngle, region ) : 0;
    MR::removeSpikes( mesh, params.iterations, minSumAngle, &region );
    if ( logTips )
        Logs::debug(
            "Zero stage gingiva: {} spike tips {}, {} left after relaxing", tipsBefore,
            params.everywhere ? "over the scan" : "near the black triangles",
            countSpikeTips( mesh, minSumAngle, region ) );
}

// the scan itself may be in several pieces, each carrying crown rings, so only those wholly near the gaps go
size_t dropPiecesCutLoose( MR::Mesh& mesh, const MR::FaceBitSet& nearGaps, MR::FaceBitSet& dropped )
{
    const MR::FaceBitSet validFaces = mesh.topology.getValidFaces();
    const MR::FaceBitSet keptPieces = MR::MeshComponents::getComponents( mesh, validFaces - nearGaps );
    const MR::FaceBitSet loosePieces = validFaces - keptPieces;
    if ( loosePieces.none() )
        return 0;
    mesh.deleteFaces( loosePieces );
    dropped |= loosePieces;
    return loosePieces.count();
}

// The scanner barely sees between two crowns: what an opening by openingHops drops there is noise.
void cleanBlackTriangles( MR::Mesh& mesh, const MR::FaceBitSet& nearGaps, const RealGingiva::ScanCleanupParams& params )
{
    if ( !params.enabled || nearGaps.none() )
        return;

    MR::FaceBitSet dropped( mesh.topology.faceSize() );
    if ( params.removeSelfIntersections )
    {
        if ( auto colliding = MR::findSelfCollidingTrianglesBS( MR::MeshPart( mesh, &nearGaps ) ) )
        {
            MR::expand( mesh.topology, *colliding );
            dropped |= *colliding & nearGaps;
        }
    }
    if ( params.openingHops > 0 )
    {
        MR::FaceBitSet opened = mesh.topology.getValidFaces() - dropped;
        MR::shrink( mesh.topology, opened, params.openingHops );
        MR::expand( mesh.topology, opened, params.openingHops );
        dropped |= ( mesh.topology.getValidFaces() - opened ) & nearGaps;
    }
    if ( dropped.any() )
        mesh.deleteFaces( dropped );

    const size_t looseFaceCount = dropPiecesCutLoose( mesh, nearGaps, dropped );
    Logs::info(
        "Zero stage gingiva: black triangles cleaned over {} faces, {} faces dropped there, {} of them fell off",
        nearGaps.count(), dropped.count(), looseFaceCount );
}

// The distance to the nearest crown ring plus the distance to the next nearest one.
MR::VertScalars measurePapillaWidth(
    const MR::Mesh& mesh, const MR::VertBitSet& nearGapVerts, const DentalContainer<MR::VertBitSet>& marginVerts )
{
    std::vector<ToothID> teeth;
    for ( const auto ring : marginVerts )
        teeth.push_back( ring.id() );
    const std::vector<MR::PointCloud> ringClouds = RealGingiva::makeRingClouds( mesh, teeth, marginVerts );

    MR::VertScalars width( mesh.topology.vertSize(), FLT_MAX );
    MR::BitSetParallelFor(
        nearGapVerts,
        [&]( const MR::VertId v )
        {
            float nearestSq = FLT_MAX;
            float nextNearestSq = FLT_MAX;
            for ( const MR::PointCloud& ringCloud : ringClouds )
            {
                const float toRingSq = RealGingiva::distanceSqToRing( ringCloud, mesh.points[v] );
                nextNearestSq = std::min( nextNearestSq, std::max( nearestSq, toRingSq ) );
                nearestSq = std::min( nearestSq, toRingSq );
            }
            if ( nextNearestSq < FLT_MAX )
                width[v] = std::sqrt( nearestSq ) + std::sqrt( nextNearestSq );
        } );
    return width;
}

void trimNarrowPapillae(
    MR::Mesh& mesh, const MR::FaceBitSet& nearGaps, const DentalContainer<MR::VertBitSet>& marginVerts,
    const RealGingiva::ScanCleanupParams& params )
{
    const MR::FaceBitSet liveNearGaps = nearGaps & mesh.topology.getValidFaces();
    if ( params.papillaTrimWidth <= 0.f || liveNearGaps.none() )
        return;
    const MR::VertBitSet nearGapVerts = MR::getIncidentVerts( mesh.topology, liveNearGaps );
    const MR::VertScalars width = measurePapillaWidth( mesh, nearGapVerts, marginVerts );

    MR::FaceBitSet narrow( mesh.topology.faceSize() );
    for ( const MR::FaceId f : liveNearGaps )
    {
        const MR::ThreeVertIds triVerts = mesh.topology.getTriVerts( f );
        if ( std::ranges::all_of( triVerts, [&]( const MR::VertId v ) { return width[v] < params.papillaTrimWidth; } ) )
            narrow.set( f );
    }
    if ( narrow.any() )
        mesh.deleteFaces( narrow );
    const size_t looseFaceCount = dropPiecesCutLoose( mesh, nearGaps, narrow );
    Logs::info(
        "Zero stage gingiva: {} faces of the papillae narrower than {:.2f} mm trimmed, {} of them fell off",
        narrow.count(), params.papillaTrimWidth, looseFaceCount );
}

// The middle of what lies between the two rings, or, where they meet edge to edge, a vertex split into that edge.
MR::VertId gapVertex( MR::Mesh& mesh, const BlackTriangleGap& gap )
{
    if ( !gap.between.empty() )
        return gap.between[gap.between.size() / 2];
    const MR::EdgeId firstPart = mesh.splitEdge( gap.leavingFirst, mesh.edgeCenter( gap.leavingFirst.undirected() ) );
    return mesh.topology.dest( firstPart );
}

struct BridgeLayout
{
    const RingLabels& labels;
    const DentalContainer<const MR::Mesh*>* toothMeshes = nullptr;
    const DentalContainer<MR::AffineXf3f>& toothXfs;
    MR::Vector3f occlusalDir;
    bool saddles = false;
    bool junctions = false;
    RealGingiva::SaddleParams saddleParams;
    float pointSpacing = 0.f; // mm between the points laid along a bridge
};

struct BridgeStats
{
    size_t saddleCount = 0;
    size_t straightCount = 0;
    size_t junctionCount = 0;
    float minSag = FLT_MAX;
    float maxSag = 0.f;
    float minClearance = FLT_MAX;
};

RealGingiva::PlacedTooth placeTooth( const BridgeLayout& layout, const int toothIndex )
{
    const ToothID tooth = layout.labels.teeth[toothIndex];
    if ( !layout.toothMeshes || !layout.toothMeshes->index()[tooth] || !layout.toothXfs.index()[tooth] )
        return {};
    return { ( *layout.toothMeshes )[tooth], layout.toothXfs[tooth] };
}

std::vector<MR::Vector3f> layOutBridge(
    const BridgeLayout& layout, const MR::Vector3f& from, const MR::Vector3f& to, const int firstTooth,
    const int secondTooth, BridgeStats& stats )
{
    const RealGingiva::PlacedTooth first = placeTooth( layout, firstTooth );
    const RealGingiva::PlacedTooth second = placeTooth( layout, secondTooth );
    if ( layout.saddles && first.mesh && second.mesh )
    {
        RealGingiva::Saddle saddle = RealGingiva::layOutSaddle(
            from, to, first, second, layout.occlusalDir, layout.saddleParams, layout.pointSpacing );
        ++stats.saddleCount;
        stats.minSag = std::min( stats.minSag, saddle.sag );
        stats.maxSag = std::max( stats.maxSag, saddle.sag );
        stats.minClearance = std::min( stats.minClearance, saddle.clearance );
        return std::move( saddle.points );
    }
    ++stats.straightCount;
    std::vector<MR::Vector3f> points;
    const int steps = std::max( 1, int( std::ceil( ( to - from ).length() / layout.pointSpacing ) ) );
    for ( int step = 1; step < steps; ++step )
        points.push_back( MR::lerp( from, to, float( step ) / float( steps ) ) );
    return points;
}

// An edge across the hole from the origin of one hole edge to the other's, through the points in that order.
bool bridgeHolesThroughPoints(
    MR::Mesh& mesh, const MR::EdgeId fromHoleEdge, const MR::EdgeId toHoleEdge, const std::vector<MR::Vector3f>& points,
    MR::VertBitSet& newVerts )
{
    const MR::EdgeId bridge = MR::makeBridgeEdge( mesh.topology, fromHoleEdge, toHoleEdge );
    if ( !bridge )
        return false;
    // the bridge keeps its far part after each split, so the points go in from `from` on
    for ( const MR::Vector3f& point : points )
        newVerts.autoResizeSet( mesh.topology.dest( mesh.splitEdge( bridge, point ) ) );
    return true;
}

// the hub of a junction is on two holes after its first bridge, so the hole is picked by the vertex it leads to
MR::EdgeId findHoleEdgeTowards( const MR::MeshTopology& topology, const MR::VertId v, const MR::VertId target )
{
    for ( const MR::EdgeId e : MR::orgRing( topology, v ) )
    {
        if ( topology.left( e ) )
            continue;
        for ( const MR::EdgeId holeEdge : MR::trackRightBoundaryLoop( topology, e ) )
            if ( topology.org( holeEdge ) == target )
                return e;
    }
    return {};
}

using ToothPair = std::pair<int, int>;

ToothPair toothPairOf( const BlackTriangleGap& gap )
{
    return std::minmax( gap.firstTooth, gap.secondTooth );
}

// The saddle points laid so far, and the tooth pairs whose bridge failed and is not tried again.
struct BridgeProgress
{
    BridgeStats stats;
    MR::VertBitSet saddleVerts;
    std::set<ToothPair> failedToothPairs;
};

bool bridgeBetween(
    MR::Mesh& mesh, const MR::VertId from, const MR::VertId to, const std::vector<MR::Vector3f>& points,
    MR::VertBitSet& saddleVerts )
{
    const MR::EdgeId fromHoleEdge = findHoleEdgeTowards( mesh.topology, from, to );
    const MR::EdgeId toHoleEdge = findHoleEdgeTowards( mesh.topology, to, from );
    return fromHoleEdge && toHoleEdge &&
        bridgeHolesThroughPoints( mesh, fromHoleEdge, toHoleEdge, points, saddleVerts );
}

void logBridgeThroughScan( const BridgeLayout& layout, const BlackTriangleGap& gap )
{
    Logs::info(
        "Zero stage gingiva: the black triangle between teeth {} and {} is not bridged, the bridge would pass through "
        "the scan",
        toString( layout.labels.teeth[gap.firstTooth] ), toString( layout.labels.teeth[gap.secondTooth] ) );
}

// An edge already joining the two ends is what makeBridgeEdge refuses; checked before anything of the mesh changes.
bool canBridge( const MR::MeshTopology& topology, const BlackTriangleGap& oneGap, const BlackTriangleGap& otherGap )
{
    // a gap with no vertex between its rings gets a new one, which no edge joins to the other end yet
    if ( oneGap.between.empty() || otherGap.between.empty() )
        return true;
    const MR::VertId oneEnd = oneGap.between[oneGap.between.size() / 2];
    const MR::VertId otherEnd = otherGap.between[otherGap.between.size() / 2];
    return oneEnd != otherEnd && !topology.findEdge( oneEnd, otherEnd );
}

bool bridgeAcross(
    MR::Mesh& mesh, const BridgeLayout& layout, const BlackTriangleGap& oneSide, const BlackTriangleGap& otherSide,
    BridgeProgress& progress )
{
    if ( !canBridge( mesh.topology, oneSide, otherSide ) )
        return false;
    const MR::VertId from = gapVertex( mesh, oneSide );
    const MR::VertId to = gapVertex( mesh, otherSide );
    BridgeStats stats = progress.stats;
    const std::vector<MR::Vector3f> points =
        layOutBridge( layout, mesh.points[from], mesh.points[to], oneSide.firstTooth, oneSide.secondTooth, stats );
    if ( RealGingiva::bridgePassesThroughScan( mesh, from, to, points ) )
    {
        logBridgeThroughScan( layout, oneSide );
        return false;
    }
    if ( !bridgeBetween( mesh, from, to, points, progress.saddleVerts ) )
        return false;
    progress.stats = stats;
    return true;
}

bool joinsSameTeeth( const BlackTriangleGap& gap, const BlackTriangleGap& otherGap )
{
    return toothPairOf( gap ) == toothPairOf( otherGap );
}

// Two gaps of one hole between the same two teeth: the black triangle between them, seen from either side.
std::optional<std::pair<BlackTriangleGap, BlackTriangleGap>> findBridgeableGaps(
    const std::vector<std::vector<BlackTriangleGap>>& gapsPerHole, const std::set<ToothPair>& failedToothPairs )
{
    for ( const std::vector<BlackTriangleGap>& gaps : gapsPerHole )
    {
        for ( size_t i = 0; i < gaps.size(); ++i )
        {
            const auto sameTeethAsThis = [&gap = gaps[i]]( const BlackTriangleGap& otherGap )
            {
                return joinsSameTeeth( gap, otherGap );
            };
            if ( failedToothPairs.contains( toothPairOf( gaps[i] ) ) ||
                 std::ranges::count_if( gaps, sameTeethAsThis ) != 2 )
                continue;
            const auto other = std::find_if( gaps.begin() + i + 1, gaps.end(), sameTeethAsThis );
            if ( other != gaps.end() )
                return std::pair{ gaps[i], *other };
        }
    }
    return {};
}

// hub: the papilla between the two teeth that are not arch neighbours; spokes: the gaps by the middle tooth
struct Junction
{
    BlackTriangleGap hub;
    std::vector<BlackTriangleGap> spokes;
};

bool involves( const BlackTriangleGap& gap, const int tooth )
{
    return gap.firstTooth == tooth || gap.secondTooth == tooth;
}

std::vector<int> sortTeethAlongArch( const std::vector<BlackTriangleGap>& gaps, const RingLabels& labels )
{
    std::vector<std::pair<int, int>> teethAlongArch;
    for ( const BlackTriangleGap& gap : gaps )
        for ( const int tooth : { gap.firstTooth, gap.secondTooth } )
            teethAlongArch.emplace_back( labels.teeth[tooth].toothIndex(), tooth );
    // the universal numbering runs on along the arch of a jaw without a break
    std::ranges::sort( teethAlongArch );
    const auto [uniqueEnd, end] = std::ranges::unique( teethAlongArch );
    teethAlongArch.erase( uniqueEnd, end );
    std::vector<int> teeth;
    for ( const auto& [archIndex, tooth] : teethAlongArch )
        teeth.push_back( tooth );
    return teeth;
}

std::optional<Junction> makeJunction( const std::vector<BlackTriangleGap>& gaps, const RingLabels& labels )
{
    const std::vector<int> teeth = sortTeethAlongArch( gaps, labels );
    if ( teeth.size() != 3 )
        return {};

    std::vector<BlackTriangleGap> hubs;
    Junction junction;
    for ( const BlackTriangleGap& gap : gaps )
        ( involves( gap, teeth[1] ) ? junction.spokes : hubs ).push_back( gap );
    const bool spokesToBothSides = junction.spokes.size() == 2 &&
        involves( junction.spokes[0], teeth[0] ) != involves( junction.spokes[1], teeth[0] );
    if ( hubs.size() != 1 || !spokesToBothSides )
        return {};
    junction.hub = hubs.front();
    return junction;
}

std::optional<Junction> findJunction(
    const std::vector<std::vector<BlackTriangleGap>>& gapsPerHole, const RingLabels& labels,
    const std::set<ToothPair>& failedToothPairs )
{
    for ( const std::vector<BlackTriangleGap>& gaps : gapsPerHole )
    {
        if ( gaps.size() != 3 )
            continue;
        if ( auto junction = makeJunction( gaps, labels );
             junction && !failedToothPairs.contains( toothPairOf( junction->hub ) ) )
            return junction;
    }
    return {};
}

bool bridgeJunction( MR::Mesh& mesh, const BridgeLayout& layout, const Junction& junction, BridgeProgress& progress )
{
    if ( !std::ranges::all_of(
             junction.spokes,
             [&]( const BlackTriangleGap& spoke ) { return canBridge( mesh.topology, junction.hub, spoke ); } ) )
        return false;
    // every gap vertex first: a gap with no vertex between its rings gets one split into its edge
    const MR::VertId hub = gapVertex( mesh, junction.hub );
    std::vector<MR::VertId> spokeEnds;
    for ( const BlackTriangleGap& spoke : junction.spokes )
        spokeEnds.push_back( gapVertex( mesh, spoke ) );
    BridgeStats stats = progress.stats;
    std::vector<std::vector<MR::Vector3f>> spokePoints;
    for ( size_t i = 0; i < spokeEnds.size(); ++i )
    {
        const BlackTriangleGap& spoke = junction.spokes[i];
        spokePoints.push_back( layOutBridge(
            layout, mesh.points[hub], mesh.points[spokeEnds[i]], spoke.firstTooth, spoke.secondTooth, stats ) );
        if ( RealGingiva::bridgePassesThroughScan( mesh, hub, spokeEnds[i], spokePoints.back() ) )
        {
            logBridgeThroughScan( layout, spoke );
            return false;
        }
    }
    for ( size_t i = 0; i < spokeEnds.size(); ++i )
        if ( !bridgeBetween( mesh, hub, spokeEnds[i], spokePoints[i], progress.saddleVerts ) )
            return false;
    ++stats.junctionCount;
    progress.stats = stats;
    return true;
}

// Bridges one black triangle, or one junction once none is left; false when there is nothing more to try.
bool bridgeNextBlackTriangle(
    MR::Mesh& mesh, const BridgeLayout& layout, const RealGingiva::ScanOpening& opening, BridgeProgress& progress )
{
    const std::vector<std::vector<BlackTriangleGap>> gapsPerHole =
        collectBlackTriangleGaps( mesh.topology, layout.labels, opening );
    if ( const auto gaps = findBridgeableGaps( gapsPerHole, progress.failedToothPairs ) )
    {
        if ( !bridgeAcross( mesh, layout, gaps->first, gaps->second, progress ) )
            progress.failedToothPairs.insert( toothPairOf( gaps->first ) );
        return true;
    }
    if ( !layout.junctions )
        return false;
    const auto junction = findJunction( gapsPerHole, layout.labels, progress.failedToothPairs );
    if ( !junction )
        return false;
    if ( !bridgeJunction( mesh, layout, *junction, progress ) )
        progress.failedToothPairs.insert( toothPairOf( junction->hub ) );
    return true;
}

// Each crown's hole is then filled on its own instead of one patch spanning the gap; crowns apart need no bridge.
BridgeProgress bridgeBlackTriangles(
    MR::Mesh& mesh, const BridgeLayout& layout, const RealGingiva::ScanOpening& opening )
{
    BridgeProgress progress;
    // each attempt either parts the rings of one hole for good or marks its tooth pair failed
    const size_t maxAttempts = 2 * layout.labels.teeth.size();
    size_t attempt = 0;
    while ( attempt < maxAttempts && bridgeNextBlackTriangle( mesh, layout, opening, progress ) )
        ++attempt;
    if ( attempt == maxAttempts )
        Logs::warn( "Zero stage gingiva: the bridging stopped after {} attempts with black triangles left", attempt );
    if ( !progress.failedToothPairs.empty() )
        Logs::warn(
            "Zero stage gingiva: {} black triangles could not be bridged and are filled with their crowns",
            progress.failedToothPairs.size() );
    return progress;
}

BridgeLayout makeBridgeLayout(
    const RealGingiva::ZeroStageInput& input, const RingLabels& labels, const MR::Mesh& mesh )
{
    const RealGingiva::BridgeParams& params = input.params.bridges;
    return {
        .labels = labels,
        .toothMeshes = input.toothMeshes,
        .toothXfs = input.toothXfs,
        .occlusalDir = input.basis.occlusalDir.normalized(),
        .saddles = params.saddles,
        .junctions = params.junctions,
        .saddleParams = params.saddle,
        .pointSpacing = std::max( mesh.averageEdgeLength(), 0.05f ) };
}

void logBridges( const BridgeStats& stats )
{
    Logs::info(
        "Zero stage gingiva: black triangles bridged by {} saddles (sag {:.2f} to {:.2f} mm, at least {:.2f} mm off "
        "the teeth) and {} straight lines; {} junctions of three crowns",
        stats.saddleCount, stats.saddleCount ? stats.minSag : 0.f, stats.maxSag,
        stats.saddleCount ? stats.minClearance : 0.f, stats.straightCount, stats.junctionCount );
}

struct RingEnd
{
    MR::EdgeId holeEdge; // out of the ring vertex, along the hole
    size_t crownSideRingVertCount = 0; // of the ring, between it and the drop at the other end of its stretch
    size_t holeIndex = 0;
};

struct RingEnds
{
    RingEnd entry; // the hole comes off the drop onto the ring here and runs on along the crown
    RingEnd exit; // the hole leaves the ring here and runs on into the drop
};

struct RingEndCandidates
{
    RingEnds bothEndsOfStretch; // the stretch between two bared runs with the ring at both its ends
    RingEnds loneEnds; // of stretches with the ring at one end only, as on the two holes a horseshoe scan's drops leave
};

void keepLongerCrownSide( RingEnd& kept, const RingEnd& candidate )
{
    if ( candidate.crownSideRingVertCount > kept.crownSideRingVertCount )
        kept = candidate;
}

bool isBaredAt(
    const MR::MeshTopology& topology, const MR::EdgeLoop& hole, const size_t position,
    const MR::VertBitSet& baredVerts )
{
    return baredVerts.test( topology.org( hole[position % hole.size()] ) );
}

// a lone bared vertex is the crown's, as fillCrownHoles takes it
bool isInBaredRun(
    const MR::MeshTopology& topology, const MR::EdgeLoop& hole, const size_t position,
    const MR::VertBitSet& baredVerts )
{
    return isBaredAt( topology, hole, position, baredVerts ) &&
        ( isBaredAt( topology, hole, position + hole.size() - 1, baredVerts ) ||
          isBaredAt( topology, hole, position + 1, baredVerts ) );
}

void collectRingEnds(
    const MR::MeshTopology& topology, const MR::EdgeLoop& hole, const size_t holeIndex, const MR::VertBitSet& ring,
    const MR::VertBitSet& baredVerts, RingEndCandidates& candidates )
{
    std::vector<size_t> baredPositions;
    for ( size_t i = 0; i < hole.size(); ++i )
        if ( isInBaredRun( topology, hole, i, baredVerts ) )
            baredPositions.push_back( i );

    for ( size_t k = 0; k < baredPositions.size(); ++k )
    {
        const size_t stretchStart = baredPositions[k] + 1;
        const size_t stretchEnd = baredPositions[( k + 1 ) % baredPositions.size()];
        // the only bared run of a hole bounds one stretch of all the rest
        const size_t stretchLength = ( stretchEnd + hole.size() - stretchStart ) % hole.size();
        if ( stretchLength < 2 )
            continue;
        size_t ringVertCount = 0;
        for ( size_t step = 0; step < stretchLength; ++step )
            if ( ring.test( topology.org( hole[( stretchStart + step ) % hole.size()] ) ) )
                ++ringVertCount;
        const RingEnd entry{
            .holeEdge = hole[stretchStart % hole.size()],
            .crownSideRingVertCount = ringVertCount,
            .holeIndex = holeIndex };
        const RingEnd exit{
            .holeEdge = hole[( stretchStart + stretchLength - 1 ) % hole.size()],
            .crownSideRingVertCount = ringVertCount,
            .holeIndex = holeIndex };
        const bool startsOnRing = ring.test( topology.org( entry.holeEdge ) );
        const bool endsOnRing = ring.test( topology.org( exit.holeEdge ) );
        if ( startsOnRing && endsOnRing )
        {
            if ( ringVertCount > candidates.bothEndsOfStretch.entry.crownSideRingVertCount )
                candidates.bothEndsOfStretch = { .entry = entry, .exit = exit };
        }
        else if ( startsOnRing )
            keepLongerCrownSide( candidates.loneEnds.entry, entry );
        else if ( endsOnRing )
            keepLongerCrownSide( candidates.loneEnds.exit, exit );
    }
}

bool areOnTwoHoles( const RingEnds& ringEnds )
{
    return ringEnds.entry.holeEdge && ringEnds.exit.holeEdge && ringEnds.entry.holeIndex != ringEnds.exit.holeIndex;
}

// Not the ring vertices furthest back: the plane of the drop runs along the ring and leaves bits of it past bared ones.
std::optional<RingEnds> findRingEnds(
    const MR::MeshTopology& topology, const MR::VertBitSet& ring, const MR::VertBitSet& baredVerts )
{
    RingEndCandidates candidates;
    const std::vector<MR::EdgeLoop> holes = MR::findRightBoundary( topology );
    for ( size_t i = 0; i < holes.size(); ++i )
        collectRingEnds( topology, holes[i], i, ring, baredVerts, candidates );

    // a bit of the ring past a bared run has both ends on the ring too, but only a few vertices between them
    const size_t longestLoneEnd =
        std::max( candidates.loneEnds.entry.crownSideRingVertCount, candidates.loneEnds.exit.crownSideRingVertCount );
    std::optional<RingEnds> ringEnds;
    if ( candidates.bothEndsOfStretch.entry.holeEdge &&
         candidates.bothEndsOfStretch.entry.crownSideRingVertCount >= longestLoneEnd )
        ringEnds = candidates.bothEndsOfStretch;
    else if ( areOnTwoHoles( candidates.loneEnds ) )
        ringEnds = candidates.loneEnds;
    return ringEnds;
}

float buccalOffset( const MR::Mesh& mesh, const RealGingiva::TerminalCap& cap, const MR::VertId v )
{
    return MR::dot( mesh.points[v] - cap.ringCenter, cap.buccalDir );
}

// 1 at the end, 0 at blendLength from it, flat at both
float capEndBlendWeight( const float lengthFromEnd, const float blendLength )
{
    const float blendPart = std::clamp( lengthFromEnd / blendLength, 0.f, 1.f );
    return ( 1.f - blendPart ) * ( 1.f - blendPart ) * ( 1.f + 2.f * blendPart );
}

// The cap runs along the tooth's margin and the ring along the scan, which part by a few tenths of a mm in height.
std::vector<MR::Vector3f> blendCapEndsIntoRing(
    const std::vector<MR::Vector3f>& capPoints, const MR::Vector3f& startRingEnd, const MR::Vector3f& finishRingEnd,
    const float blendLength )
{
    std::vector<MR::Vector3f> blendedPoints = capPoints;
    if ( capPoints.size() < 2 || blendLength <= 0.f )
        return blendedPoints;
    std::vector<float> lengthFromStart( capPoints.size(), 0.f );
    for ( size_t i = 1; i < capPoints.size(); ++i )
        lengthFromStart[i] = lengthFromStart[i - 1] + ( capPoints[i] - capPoints[i - 1] ).length();
    const float capLength = lengthFromStart.back();
    const float clampedBlendLength = std::min( blendLength, 0.5f * capLength );
    if ( clampedBlendLength <= 0.f )
        return blendedPoints;
    const MR::Vector3f startShift = startRingEnd - capPoints.front();
    const MR::Vector3f finishShift = finishRingEnd - capPoints.back();
    for ( size_t i = 0; i < capPoints.size(); ++i )
        blendedPoints[i] += capEndBlendWeight( lengthFromStart[i], clampedBlendLength ) * startShift +
            capEndBlendWeight( capLength - lengthFromStart[i], clampedBlendLength ) * finishShift;
    return blendedPoints;
}

// A bridge along the cap from the buccal end of the ring to the lingual one makes the crown hole a loop again.
MR::Expected<void> bridgeBehindTerminalTooth(
    MR::Mesh& mesh, const RealGingiva::TerminalCap& cap, const MR::VertBitSet& ring,
    const MR::VertBitSet& openedVertsOfCap, const MR::VertBitSet& allMarginVerts, const float capEndBlend,
    MR::VertBitSet& bridgeVerts )
{
    // only this cap's drop: where all crowns touch, the other terminal tooth's drop is on the crown side of this hole
    const std::optional<RingEnds> ringEnds = findRingEnds( mesh.topology, ring, openedVertsOfCap - allMarginVerts );
    if ( !ringEnds )
        return MR::unexpected(
            fmt::format(
                "The crown ring of terminal tooth {} does not reach the dropped scan on both sides",
                toString( cap.tooth ) ) );
    const MR::VertId entryEnd = mesh.topology.org( ringEnds->entry.holeEdge );
    const MR::VertId exitEnd = mesh.topology.org( ringEnds->exit.holeEdge );
    const bool entryIsBuccal = buccalOffset( mesh, cap, entryEnd ) >= buccalOffset( mesh, cap, exitEnd );
    const MR::VertId buccalEnd = entryIsBuccal ? entryEnd : exitEnd;
    const MR::VertId lingualEnd = entryIsBuccal ? exitEnd : entryEnd;
    const MR::EdgeId buccalHoleEdge = entryIsBuccal ? ringEnds->entry.holeEdge : ringEnds->exit.holeEdge;
    const MR::EdgeId lingualHoleEdge = entryIsBuccal ? ringEnds->exit.holeEdge : ringEnds->entry.holeEdge;

    const MR::Vector3f& buccalEndPos = mesh.points[buccalEnd];
    const MR::Vector3f& lingualEndPos = mesh.points[lingualEnd];
    const bool capStartsBuccal = !cap.points.empty() &&
        ( cap.points.front() - buccalEndPos ).length() + ( cap.points.back() - lingualEndPos ).length() <=
            ( cap.points.front() - lingualEndPos ).length() + ( cap.points.back() - buccalEndPos ).length();
    const std::vector<MR::Vector3f> blendedCapPoints = blendCapEndsIntoRing(
        cap.points, capStartsBuccal ? buccalEndPos : lingualEndPos, capStartsBuccal ? lingualEndPos : buccalEndPos,
        capEndBlend );

    // a cap point closer than this to a ring end would leave a sliver edge there
    const float minGap = 0.5f * mesh.averageEdgeLength();
    std::vector<MR::Vector3f> capPoints;
    for ( const MR::Vector3f& capPoint : blendedCapPoints )
        if ( ( capPoint - buccalEndPos ).length() >= minGap && ( capPoint - lingualEndPos ).length() >= minGap )
            capPoints.push_back( capPoint );
    if ( !bridgeHolesThroughPoints( mesh, buccalHoleEdge, lingualHoleEdge, capPoints, bridgeVerts ) )
        return MR::unexpected( fmt::format( "Failed to bridge the ring of terminal tooth {}", toString( cap.tooth ) ) );
    Logs::info(
        "Zero stage gingiva: the ring of terminal tooth {} bridged along {} cap points", toString( cap.tooth ),
        capPoints.size() );
    return {};
}

MR::FaceBitSet computeInterproximalFaces(
    const MR::MeshTopology& topology, const DentalContainer<MR::FaceBitSet>& underTooth, const int overlapHops )
{
    std::vector<const MR::FaceBitSet*> patches;
    for ( const auto patch : underTooth )
        patches.push_back( &*patch );
    std::vector<MR::FaceBitSet> expandedPatches( patches.size() );
    MR::ParallelFor(
        expandedPatches,
        [&]( const size_t i )
        {
            expandedPatches[i] = *patches[i];
            MR::expand( topology, expandedPatches[i], overlapHops );
        } );

    MR::FaceBitSet interproximal;
    for ( size_t i = 0; i + 1 < expandedPatches.size(); ++i )
        for ( size_t j = i + 1; j < expandedPatches.size(); ++j )
            interproximal |= expandedPatches[i] & expandedPatches[j];

    MR::FaceBitSet underTeeth;
    for ( const MR::FaceBitSet* patch : patches )
        underTeeth |= *patch;
    return interproximal - underTeeth;
}

// A key vertex the cleanup deleted moves to the nearest vertex left; a point dragged near a gap can be one.
MR::Expected<std::vector<MR::VertId>> keepKeyVertsOnScan(
    const MR::Mesh& mesh, const std::vector<MR::VertId>& keyVerts )
{
    const MR::VertBitSet& validVerts = mesh.topology.getValidVerts();
    const MR::FaceBitSet& validFaces = mesh.topology.getValidFaces();
    std::vector<MR::VertId> keptKeyVerts;
    keptKeyVerts.reserve( keyVerts.size() );
    for ( const MR::VertId v : keyVerts )
    {
        const MR::VertId keptVert =
            validVerts.test( v ) ? v : GeometryUtils::findClosestVertOnFaces( mesh, mesh.points[v], validFaces );
        if ( keptKeyVerts.empty() || keptKeyVerts.back() != keptVert )
            keptKeyVerts.push_back( keptVert );
    }
    while ( keptKeyVerts.size() > 1 && keptKeyVerts.front() == keptKeyVerts.back() )
        keptKeyVerts.pop_back();
    if ( keptKeyVerts.size() < 3 )
        return MR::unexpected( "The trimline lost its points to the cleanup of the black triangles" );
    return keptKeyVerts;
}

void repairScanBeforeCut(
    MR::Mesh& mesh, const MR::VertBitSet& allMarginVerts, const DataModel::ScanRepairParams& params )
{
    const RealGingiva::ScanRepair repair = RealGingiva::repairScan( mesh, allMarginVerts, params );
    if ( repair.removedFaceCount == 0 )
        return;
    Logs::info(
        "Zero stage gingiva: the scan repaired before the cut, {} faces through tunnels and {} self-intersecting "
        "ones found, {} faces cut out with those around; {} holes inside the scan filled, {} reaching its edge left "
        "to the cut",
        repair.tunnelFaceCount, repair.selfIntersectingFaceCount, repair.removedFaceCount, repair.filledHoleCount,
        repair.openHoleCount );
}

constexpr int cFoldRelaxIterations = 3;

MR::VertBitSet collectSmoothableVerts( const MR::Mesh& mesh, const DataModel::RealGingivaMarkup& markup )
{
    const MR::MeshTopology& topology = mesh.topology;
    const DataModel::GingivaRegions& regions = markup.exportRegions;
    MR::VertBitSet smoothableVerts =
        topology.getValidVerts() - MR::getIncidentVerts( topology, regions.wall | regions.bottom );
    for ( const auto patch : markup.underTooth )
        smoothableVerts -= MR::getIncidentVerts( topology, *patch ) - MR::getInnerVerts( topology, *patch );
    return smoothableVerts - topology.findBdVerts();
}

MR::VertBitSet findFoldedEdgeVerts( const MR::Mesh& mesh, const MR::VertBitSet& verts )
{
    MR::VertBitSet foldedVerts( verts.size() );
    for ( const MR::UndirectedEdgeId ue : MR::getInnerEdges( mesh.topology, verts ) )
        if ( mesh.dihedralAngleCos( ue ) < RealGingiva::cFoldedEdgeAngleCos )
        {
            foldedVerts.set( mesh.topology.org( ue ) );
            foldedVerts.set( mesh.topology.dest( ue ) );
        }
    return foldedVerts & verts;
}

void smoothZeroStageSpikes(
    MR::Mesh& mesh, const DataModel::RealGingivaMarkup& markup, const RealGingiva::SpikeRemovalParams& params )
{
    if ( !params.enabled || params.iterations <= 0 )
        return;
    const MR::VertBitSet smoothableVerts = collectSmoothableVerts( mesh, markup );
    const float minSumAngle = std::clamp( params.minSumAngleDeg, 0.f, 360.f ) * MR::PI_F / 180.f;
    // the counts only feed the debug line, and each is a scan of the whole region
    const bool logsCounts = Logs::isLevelEnabled( spdlog::level::debug );
    const size_t tipsBefore = logsCounts ? countSpikeTips( mesh, minSumAngle, smoothableVerts ) : 0;
    MR::removeSpikes( mesh, params.iterations, minSumAngle, &smoothableVerts );
    const size_t foldedBefore = logsCounts ? findFoldedEdgeVerts( mesh, smoothableVerts ).count() : 0;
    for ( int iteration = 0; iteration < params.iterations; ++iteration )
    {
        MR::VertBitSet foldedVerts = findFoldedEdgeVerts( mesh, smoothableVerts );
        if ( foldedVerts.none() )
            break;
        MR::expand( mesh.topology, foldedVerts, 1 );
        foldedVerts &= smoothableVerts;
        MR::relax( mesh, { { .iterations = cFoldRelaxIterations, .region = &foldedVerts } } );
    }
    mesh.invalidateCaches();
    if ( logsCounts )
        Logs::debug(
            "Zero stage gingiva: spike tips {} -> {}, vertices of edges folded sharper than {:.0f} degrees {} -> {}",
            tipsBefore, countSpikeTips( mesh, minSumAngle, smoothableVerts ), RealGingiva::cFoldedEdgeAngleDeg,
            foldedBefore, findFoldedEdgeVerts( mesh, smoothableVerts ).count() );
}

constexpr float cDegeneracyMaxDeviation = 0.01f; // mm
constexpr float cBottomEdgeLength = 2.f; // mm
constexpr int cBottomMaxEdgeSplits = 100000;

// the flat bottom fill is a fan of slivers; split inside and flipped it stays in its plane
void refineBottom( RealGingiva::ZeroStageResult& result )
{
    MR::Mesh& mesh = result.mesh;
    MR::FaceBitSet& bottom = result.markup.exportRegions.bottom;
    if ( bottom.none() )
        return;
    float longestRingEdge = 0.f;
    for ( const MR::UndirectedEdgeId ue : result.markup.exportRegions.bottomBoundary )
        longestRingEdge = std::max( longestRingEdge, mesh.edgeLength( ue ) );
    MR::SubdivideSettings subdivideSettings;
    // shorter than a ring edge left unsplit, its face is split and flipped without end into points on its line
    subdivideSettings.maxEdgeLen = std::max( cBottomEdgeLength, longestRingEdge );
    subdivideSettings.maxEdgeSplits = cBottomMaxEdgeSplits;
    subdivideSettings.region = &bottom;
    // a split of the base ring would halve a face of the wall, which no region would hold
    subdivideSettings.beforeEdgeSplit = [&]( const MR::EdgeId e )
    {
        return MR::contains( bottom, mesh.topology.left( e ) ) && MR::contains( bottom, mesh.topology.right( e ) );
    };
    MR::subdivideMesh( mesh, subdivideSettings );
    (void)MR::makeDeloneEdgeFlips( mesh, { .region = &bottom }, 10 );
    mesh.invalidateCaches();
    result.markup.exportRegions.restoreBottomBoundary( mesh.topology );
}

MR::VertBitSet collectHeldVerts( const MR::Mesh& mesh, const RealGingiva::ZeroStageResult& result )
{
    const MR::MeshTopology& topology = mesh.topology;
    MR::VertBitSet heldVerts = result.wallSeeds | topology.findBdVerts() |
        MR::getIncidentVerts( topology, result.markup.exportRegions.bottom );
    for ( const auto patch : result.markup.underTooth )
        heldVerts |= MR::getIncidentVerts( topology, *patch ) - MR::getInnerVerts( topology, *patch );
    return heldVerts;
}

void dropDeletedElements( RealGingiva::ZeroStageResult& result )
{
    const MR::MeshTopology& topology = result.mesh.topology;
    DataModel::RealGingivaMarkup& markup = result.markup;
    DataModel::GingivaRegions& regions = markup.exportRegions;
    regions.dropDeletedFaces( topology );
    markup.deformable &= topology.getValidFaces();
    for ( auto patch : markup.underTooth )
        *patch &= topology.getValidFaces();
    for ( auto socket : markup.toothSockets )
        *socket &= topology.getValidFaces();
    result.wallSeeds &= topology.getValidVerts();
}

size_t countDegenerateFaces( const MR::Mesh& mesh )
{
    return MR::findDegenerateFaces( mesh, RealGingiva::cDegenerateAspectRatio ).value_or( MR::FaceBitSet{} ).count();
}

// only collapses, never a split: a new face would belong to no region of the markup
void fixZeroStageDegeneracies( RealGingiva::ZeroStageResult& result )
{
    MR::Mesh& mesh = result.mesh;
    const size_t degenerateBefore = countDegenerateFaces( mesh );
    if ( degenerateBefore == 0 )
        return;
    MR::FaceBitSet region =
        mesh.topology.getValidFaces() - MR::getIncidentFaces( mesh.topology, collectHeldVerts( mesh, result ) );
    const auto fixed = MR::fixMeshDegeneracies(
        mesh,
        { .maxDeviation = cDegeneracyMaxDeviation,
          .criticalTriAspectRatio = RealGingiva::cDegenerateAspectRatio,
          .region = &region,
          .mode = MR::FixMeshDegeneraciesParams::Mode::Decimate } );
    if ( !fixed )
    {
        Logs::info( "Zero stage gingiva: degenerate faces not fixed: {}", fixed.error() );
        return;
    }
    dropDeletedElements( result );
    Logs::info(
        "Zero stage gingiva: faces thinner than 1:{:.0f} {} -> {}", RealGingiva::cDegenerateAspectRatio,
        degenerateBefore, countDegenerateFaces( mesh ) );
}

constexpr int cCrossingRelaxRounds = 8;
constexpr int cCrossingRelaxIterations = 5;
constexpr int cCrossingRelaxHops = 2;

size_t countSelfIntersectingFaces( const MR::Mesh& mesh )
{
    return MR::findSelfCollidingTrianglesBS( mesh ).value_or( MR::FaceBitSet{} ).count();
}

// a round that leaves as many self-intersections as it found is taken back, and the relax stops there
void relaxSelfIntersections( MR::Mesh& mesh, const MR::VertBitSet& relaxableVerts, const std::string_view where )
{
    const size_t crossingBefore = countSelfIntersectingFaces( mesh );
    size_t crossingNow = crossingBefore;
    for ( int round = 0; round < cCrossingRelaxRounds && crossingNow > 0; ++round )
    {
        auto crossingFaces = MR::findSelfCollidingTrianglesBS( mesh );
        if ( !crossingFaces )
            break;
        MR::VertBitSet relaxedVerts = MR::getIncidentVerts( mesh.topology, *crossingFaces );
        MR::expand( mesh.topology, relaxedVerts, cCrossingRelaxHops );
        relaxedVerts &= relaxableVerts;
        if ( relaxedVerts.none() )
            break;
        const MR::VertCoords pointsBefore = mesh.points;
        MR::relax( mesh, { { .iterations = cCrossingRelaxIterations, .region = &relaxedVerts } } );
        mesh.invalidateCaches();
        const size_t crossingAfter = countSelfIntersectingFaces( mesh );
        if ( crossingAfter >= crossingNow )
        {
            mesh.points = pointsBefore;
            mesh.invalidateCaches();
            break;
        }
        crossingNow = crossingAfter;
    }
    Logs::info(
        "Zero stage gingiva: {} relaxed, self-intersecting faces {} -> {}", where, crossingBefore, crossingNow );
}

size_t countPatchSelfCrossings( const std::vector<MR::FaceFace>& pairs, const MR::FaceBitSet& patch )
{
    return size_t(
        std::ranges::count_if(
            pairs, [&patch]( const MR::FaceFace& pair )
            { return MR::contains( patch, pair.aFace ) && MR::contains( patch, pair.bFace ); } ) );
}

void replacePatchInMarkup(
    DataModel::RealGingivaMarkup& markup, const ToothID tooth, const MR::FaceBitSet& oldPatch,
    const MR::FaceBitSet& newPatch )
{
    DataModel::GingivaRegions& regions = markup.exportRegions;
    // a patch lies under its crown, never on the wall or the bottom; underTooth itself is set below
    std::vector<MR::FaceBitSet*> faceSets{ &regions.crown, &regions.interproximal, &markup.deformable };
    for ( auto socket : markup.toothSockets )
        faceSets.push_back( &socket.value() );
    for ( MR::FaceBitSet* faces : faceSets )
        if ( faces->intersects( oldPatch ) )
        {
            *faces -= oldPatch;
            *faces |= newPatch;
        }
    markup.underTooth[tooth] = newPatch;
}

// filled flat in the plane of its ring and laid out with even weights, a patch over a convex ring cannot fold
std::optional<MR::FaceBitSet> relayPatchFlat(
    MR::Mesh& mesh, const MR::FaceBitSet& patch, const DataModel::UnderToothParams& params )
{
    const std::vector<MR::EdgeLoop> holes = MR::delRegionKeepBd( mesh, patch );
    if ( holes.size() != 1 || holes.front().empty() )
        return std::nullopt;
    const MR::EdgeId holeEdge = holes.front().front();
    auto plan = MR::fillContours2DPlan( mesh, holeEdge );
    if ( !plan )
        return std::nullopt;
    MR::FaceBitSet newPatch;
    MR::executeHoleFillPlan( mesh, holeEdge, *plan, &newPatch );
    MR::UndirectedEdgeBitSet ringEdges;
    for ( const MR::EdgeId e : holes.front() )
        ringEdges.autoResizeSet( e.undirected() );
    RealGingiva::subdividePatch(
        mesh, newPatch, ringEdges, ringEdges, params.maxEdgeLen, std::max( params.maxEdgeSplits, 0 ) );
    MR::positionVertsSmoothly(
        mesh, MR::getInnerVerts( mesh.topology, newPatch ), MR::EdgeWeights::Unit, MR::VertexMass::Unit );
    mesh.invalidateCaches();
    return newPatch;
}

void relayFoldedPatches( RealGingiva::ZeroStageResult& result, const DataModel::UnderToothParams& params )
{
    const auto pairs = MR::findSelfCollidingTriangles( result.mesh );
    if ( !pairs )
        return;
    for ( const auto patch : result.markup.underTooth )
    {
        const size_t crossingsBefore = countPatchSelfCrossings( *pairs, *patch );
        if ( crossingsBefore == 0 )
            continue;
        const ToothID tooth = patch.id();
        const MR::FaceBitSet oldPatch = *patch;
        RealGingiva::ZeroStageResult kept = result;
        const auto newPatch = relayPatchFlat( result.mesh, oldPatch, params );
        const auto pairsAfter =
            newPatch ? MR::findSelfCollidingTriangles( result.mesh ) : MR::Expected<std::vector<MR::FaceFace>>{};
        const size_t crossingsAfter =
            newPatch && pairsAfter ? countPatchSelfCrossings( *pairsAfter, *newPatch ) : crossingsBefore;
        if ( crossingsAfter >= crossingsBefore )
        {
            result = std::move( kept );
            Logs::info(
                "Zero stage gingiva: the patch under tooth {} crosses itself at {} pairs, laying it flat did not help",
                toString( tooth ), crossingsBefore );
            continue;
        }
        replacePatchInMarkup( result.markup, tooth, oldPatch, *newPatch );
        Logs::info(
            "Zero stage gingiva: the patch under tooth {} laid flat, its pairs crossing itself {} -> {}",
            toString( tooth ), crossingsBefore, crossingsAfter );
    }
}

void relaxZeroStageSelfIntersections( RealGingiva::ZeroStageResult& result )
{
    MR::Mesh& mesh = result.mesh;
    const MR::VertBitSet wallInnerVerts =
        MR::getInnerVerts( mesh.topology, result.markup.exportRegions.wall ) - collectHeldVerts( mesh, result );
    relaxSelfIntersections( mesh, wallInnerVerts, "the wall" );
}

void smoothCrownRings( const RealGingiva::ZeroStageInput& input, const RingLabels& ringLabels, MR::Mesh& mesh )
{
    if ( !input.toothMeshes )
        return;
    const RealGingiva::MarginCorrection correction = RealGingiva::correctMargins(
        mesh, ringLabels, *input.toothMeshes, input.toothXfs, input.params.marginCorrection );
    if ( correction.movedRingVertCount == 0 )
        return;
    Logs::info(
        "Zero stage gingiva: the crown rings smoothed, {} vertices moved by up to {:.2f} mm; {} vertices round them "
        "blended, {} of them pushed out of a tooth",
        correction.movedRingVertCount, correction.maxRingShift, correction.blendedVertCount,
        correction.pushedOutVertCount );
}

ToothID findBorderingTooth(
    const MR::MeshTopology& topology, const MR::FaceId face, const DentalContainer<MR::FaceBitSet>& underTooth )
{
    ToothID borderingTooth;
    int mostSharedEdges = 0;
    for ( const auto patch : underTooth )
    {
        int sharedEdgeCount = 0;
        for ( const MR::EdgeId e : MR::leftRing( topology, face ) )
            if ( MR::contains( *patch, topology.right( e ) ) )
                ++sharedEdgeCount;
        if ( sharedEdgeCount > mostSharedEdges )
        {
            mostSharedEdges = sharedEdgeCount;
            borderingTooth = patch.id();
        }
    }
    return borderingTooth;
}

// a fill spanning two patches is parted between them, each growing into it a hop at a time; the faces never reached
size_t growPatchesOverCrownFills(
    const MR::MeshTopology& topology, DentalContainer<MR::FaceBitSet>& underTooth, MR::FaceBitSet unreachedFaces )
{
    std::vector<std::pair<MR::FaceId, ToothID>> claimedFaces;
    do
    {
        claimedFaces.clear();
        for ( const MR::FaceId f : unreachedFaces )
            if ( const ToothID tooth = findBorderingTooth( topology, f, underTooth ); tooth.isValid() )
                claimedFaces.emplace_back( f, tooth );
        for ( const auto& [face, tooth] : claimedFaces )
        {
            underTooth[tooth].autoResizeSet( face );
            unreachedFaces.reset( face );
        }
    }
    while ( !claimedFaces.empty() );
    return unreachedFaces.count();
}

void assignCrownFillsToTeeth( const MR::Mesh& mesh, DataModel::RealGingivaMarkup& markup )
{
    const MR::FaceBitSet crownFills = markup.exportRegions.crown - RealGingiva::unionOfPatches( markup.underTooth );
    const size_t unassignedFaceCount = growPatchesOverCrownFills( mesh.topology, markup.underTooth, crownFills );
    // a crown face of no patch is collar once the zero stage is saved, as the crown is the union of the patches
    markup.exportRegions.crown -= crownFills;
    markup.exportRegions.crown |= RealGingiva::unionOfPatches( markup.underTooth );
    if ( unassignedFaceCount > 0 )
        Logs::warn(
            "Zero stage gingiva: {} faces filled under the crowns border no patch, left to the collar",
            unassignedFaceCount );
}

// a fill reaching the bottom is made up, not scan, whichever marking its cut had most of
void markWallFillsReachingBottom(
    const MR::Mesh& mesh, DataModel::GingivaRegions& regions, const MR::FaceBitSet& wallFill,
    const MR::FaceId firstNewFace )
{
    const MR::MeshTopology& topology = mesh.topology;
    const MR::FaceBitSet unmarkedFaces = topology.getValidFaces() - regions.wall - regions.bottom - regions.crown;
    const MR::VertBitSet bottomVerts = MR::getIncidentVerts( topology, regions.bottom );
    const MR::FaceBitSet unmarkedFill = wallFill & unmarkedFaces;
    for ( const MR::FaceBitSet& fillPiece : MR::MeshComponents::getAllComponents( { mesh, &unmarkedFill } ) )
        if ( MR::getIncidentVerts( topology, fillPiece ).intersects( bottomVerts ) )
            regions.wall |= fillPiece;
    // a face beside the fill split at its rim may keep a vertex of the bottom in the half that stays scan
    MR::FaceBitSet splitHalves = unmarkedFaces - wallFill;
    splitHalves.reset( MR::FaceId( 0 ), std::min( size_t( firstNewFace ), splitHalves.size() ) );
    for ( const MR::FaceId f : splitHalves )
    {
        const MR::ThreeVertIds faceVerts = topology.getTriVerts( f );
        if ( bottomVerts.test( faceVerts[0] ) || bottomVerts.test( faceVerts[1] ) || bottomVerts.test( faceVerts[2] ) )
            regions.wall.autoResizeSet( f );
    }
}

void addMarginsToWallSeeds( RealGingiva::ZeroStageResult& result )
{
    for ( const auto patch : result.markup.underTooth )
        result.wallSeeds |= MR::getBoundaryVerts( result.mesh.topology, &*patch );
}

// measured against the zero stage itself, every crossing is new: the scan's own folds are cut too, unlike on a stage
void cutOutZeroStageCrossings( RealGingiva::ZeroStageResult& result, const RealGingiva::ZeroStageInput& input )
{
    MR::Mesh& mesh = result.mesh;
    DataModel::RealGingivaMarkup& markup = result.markup;
    const MR::FaceBitSet patches = RealGingiva::unionOfPatches( markup.underTooth );
    const MR::FaceBitSet collar = markup.deformable - patches;
    if ( collar.none() )
        return;
    const MR::Mesh referenceMesh = mesh;
    const std::vector<MR::FaceFace> noReferenceCrossings;
    MR::FaceBitSet zone = markup.deformable;
    const RealGingiva::CrossingCleanupContext context{
        .referenceMesh = &referenceMesh,
        .referenceCrossings = &noReferenceCrossings,
        .crownEdgeLength = RealGingiva::longestInnerEdge( mesh, patches ),
        .collarEdgeLength = GeometryUtils::getAverageEdgeLength( MR::MeshPart( mesh, &collar ) ),
        .logName = "Zero stage gingiva cleanup" };
    if ( const auto cleaned =
             RealGingiva::cleanUpCrossings( mesh, markup.exportRegions, zone, input.crossingCleanup, context );
         !cleaned )
        Logs::warn( "Zero stage gingiva: the crossings were not cut out: {}", cleaned.error() );
    else
    {
        const MR::FaceId firstNewFace( mesh.topology.faceSize() );
        const auto wallFill =
            RealGingiva::refillWallCrossings( mesh, markup.exportRegions, zone, input.crossingCleanup, context );
        if ( !wallFill )
            Logs::warn( "Zero stage gingiva: the crossings of the wall were not cut out: {}", wallFill.error() );
        else if ( wallFill->any() )
            markWallFillsReachingBottom( mesh, markup.exportRegions, *wallFill, firstNewFace );
    }
    dropDeletedElements( result );
    assignCrownFillsToTeeth( mesh, markup );
    addMarginsToWallSeeds( result );
    markup.exportRegions.interproximal =
        computeInterproximalFaces( mesh.topology, markup.underTooth, input.params.interproximalOverlapHops );
    markup.deformable = mesh.topology.getValidFaces() - markup.exportRegions.wall - markup.exportRegions.bottom;
    markup.toothSockets = RealGingiva::computeToothSockets( mesh, markup, input.params.socketRadius );
}

// The scan made ready for the cut, and what the later steps need to know of how it was made so.
struct PreparedScan
{
    std::vector<MR::VertId> trimlineKeyVerts; // the line's points, moved off the vertices the cleanup deleted
    RealGingiva::ScanOpening opening; // left on the edge of the scan dropped behind the terminal teeth
    MR::VertBitSet bridgeVerts; // laid along the caps behind the terminal teeth
    DentalContainer<MR::FaceBitSet> underTooth;
};

// Spikes, threads and needles of the scan where crowns touch, which no fill closes neatly.
MR::Expected<std::vector<MR::VertId>> cleanScanAtBlackTriangles(
    const RealGingiva::ZeroStageInput& input, MR::Mesh& mesh, const RingLabels& ringLabels )
{
    const RealGingiva::ZeroStageParams& params = input.params;
    const MR::FaceBitSet nearGaps = facesNearPoints(
        mesh, findBlackTrianglePoints( mesh, collectBlackTriangleGaps( mesh.topology, ringLabels, {} ) ),
        params.cleanup.radius );
    // the tips first: a spike is what most of the self-intersections there come from
    removeScanSpikes( mesh, nearGaps, params.spikes );
    cleanBlackTriangles( mesh, nearGaps, params.cleanup );
    trimNarrowPapillae( mesh, nearGaps, input.marginVerts, params.cleanup );
    return keepKeyVertsOnScan( mesh, input.trimlineKeyVerts );
}

// Black triangles cleaned and bridged, the scan behind the terminal teeth dropped, the crown holes filled.
MR::Expected<PreparedScan> prepareScan(
    const RealGingiva::ZeroStageInput& input, MR::Mesh& mesh, const MR::VertBitSet& allMarginVerts,
    const MR::ProgressCallback& progress )
{
    const RealGingiva::ZeroStageParams& params = input.params;
    repairScanBeforeCut( mesh, allMarginVerts, params.repair );
    // before anything is bridged: deleteFaces takes every lone edge with it, and a bridge is lone edges until filled
    const RingLabels ringLabels = labelRingVerts( mesh.topology, input.marginVerts );
    smoothCrownRings( input, ringLabels, mesh );
    PreparedScan prepared;
    auto keptKeyVerts = cleanScanAtBlackTriangles( input, mesh, ringLabels );
    if ( !keptKeyVerts )
        return MR::unexpected( keptKeyVerts.error() );
    prepared.trimlineKeyVerts = std::move( *keptKeyVerts );
    if ( !MR::reportProgress( progress, 0.3f ) )
        return MR::unexpectedOperationCanceled();

    if ( !input.terminalCaps.empty() )
    {
        DroppedScan dropped = dropScanBehindTerminalTeeth( mesh, input.terminalCaps, allMarginVerts );
        for ( size_t i = 0; i < input.terminalCaps.size(); ++i )
        {
            const RealGingiva::TerminalCap& cap = input.terminalCaps[i];
            if ( auto bridged = bridgeBehindTerminalTooth(
                     mesh, cap, input.marginVerts[cap.tooth], dropped.openedVertsOfCaps[i], allMarginVerts,
                     params.terminalSeam.capEndBlend, prepared.bridgeVerts );
                 !bridged )
                return MR::unexpected( bridged.error() );
        }
        prepared.opening = std::move( dropped.opening );
    }

    const RealGingiva::ScanOpening openingOffRings{
        .verts = prepared.opening.verts - allMarginVerts,
        .cutRimVerts = prepared.opening.cutRimVerts - allMarginVerts };
    MR::VertBitSet saddleVerts;
    if ( params.bridges.enabled )
    {
        BridgeProgress bridges =
            bridgeBlackTriangles( mesh, makeBridgeLayout( input, ringLabels, mesh ), openingOffRings );
        logBridges( bridges.stats );
        saddleVerts = std::move( bridges.saddleVerts );
    }
    if ( !MR::reportProgress( progress, 0.6f ) )
        return MR::unexpectedOperationCanceled();

    auto underTooth =
        RealGingiva::fillCrownHoles( mesh, input.marginVerts, openingOffRings, saddleVerts, params.underTooth );
    if ( !underTooth )
        return MR::unexpected( underTooth.error() );
    prepared.underTooth = std::move( *underTooth );
    if ( !input.terminalCaps.empty() )
        smoothTerminalSeams( mesh, prepared.opening.verts, allMarginVerts, params.terminalSeam );
    if ( !MR::reportProgress( progress, 1.f ) )
        return MR::unexpectedOperationCanceled();
    return prepared;
}

// Cuts along the line and carries the crown patches over to the cut mesh.
MR::Expected<void> cutAlongTrimline(
    const RealGingiva::ZeroStageInput& input, MR::Mesh& mesh, const MR::VertBitSet& allMarginVerts,
    PreparedScan& prepared )
{
    MR::FaceMap new2OldFaces;
    auto cut = input.terminalCaps.empty()
        ? cutAtTrimline( mesh, prepared.trimlineKeyVerts, allMarginVerts, new2OldFaces )
        : cutAlongArcs(
              mesh, prepared.trimlineKeyVerts, input.terminalCaps, prepared.opening.verts, allMarginVerts,
              new2OldFaces );
    if ( !cut )
        return MR::unexpected( cut.error() );
    for ( auto patch : prepared.underTooth )
        *patch = GeometryUtils::findNewFaces( new2OldFaces, *patch ) & mesh.topology.getValidFaces();
    return {};
}

// Only the cut is left open, and as a loop a wall can grow from.
void closeCutBoundary(
    MR::Mesh& mesh, const std::vector<MR::VertId>& trimlineKeyVerts, const RealGingiva::UnderToothParams& params )
{
    RealGingiva::fillHolesOffTheCut( mesh, trimlineKeyVerts, params );
    // a cut through a vertex pinches the boundary there, and a wall grown from such a loop collapses
    MR::duplicateMultiHoleVertices( mesh );
}

bool hasVertsBelow( const MR::Mesh& mesh, const MR::VertBitSet& verts, const MR::Plane3f& plane )
{
    for ( const MR::VertId v : verts )
        if ( plane.distance( mesh.points[v] ) < 0.f )
            return true;
    return false;
}

bool isLoopOfCutEdges(
    const MR::MeshTopology& topology, const MR::EdgeId holeEdge, const MR::UndirectedEdgeBitSet& cutEdges )
{
    for ( const MR::EdgeId e : MR::trackRightBoundaryLoop( topology, holeEdge ) )
        if ( !cutEdges.test( e.undirected() ) )
            return false;
    return true;
}

// A loop of the plane's edges alone is a dip inside the scan, unless every loop is: then the longest is the line's.
MR::Expected<void> fillHolesInPlane( MR::Mesh& mesh, const MR::UndirectedEdgeBitSet& cutEdges )
{
    const std::vector<MR::EdgeId> holeEdges = mesh.topology.findHoleRepresentiveEdges();
    std::vector<MR::EdgeId> planeHoleEdges;
    for ( const MR::EdgeId holeEdge : holeEdges )
        if ( isLoopOfCutEdges( mesh.topology, holeEdge, cutEdges ) )
            planeHoleEdges.push_back( holeEdge );
    if ( !planeHoleEdges.empty() && planeHoleEdges.size() == holeEdges.size() )
        planeHoleEdges.erase(
            std::max_element(
                planeHoleEdges.begin(), planeHoleEdges.end(),
                [&mesh]( const MR::EdgeId oneEdge, const MR::EdgeId otherEdge )
                { return mesh.holePerimeter( oneEdge ) < mesh.holePerimeter( otherEdge ); } ) );
    if ( planeHoleEdges.empty() )
        return {};
    if ( auto filled = MR::fillContours2D( mesh, planeHoleEdges ); !filled )
        return MR::unexpected( fmt::format( "Failed to close the scan cut by the base plane: {}", filled.error() ) );
    Logs::info( "Zero stage gingiva: {} holes the base plane cut inside the scan closed flat", planeHoleEdges.size() );
    return {};
}

// Cut by the plane the clearance above the base ring's, keeping the piece with the crowns.
MR::Expected<void> cutBelowBase(
    MR::Mesh& mesh, const DentalContainer<MR::FaceBitSet>& underTooth, const MR::VertBitSet& marginVerts,
    const DentalUtils::GingivaGeneratorParams& fakeGingivaParams, const float clearance )
{
    MR::Plane3f cutPlane = RealGingiva::makeBasePlane( fakeGingivaParams );
    cutPlane.d += clearance;
    if ( !hasVertsBelow( mesh, mesh.topology.getValidVerts(), cutPlane ) )
        return {};
    const MR::VertBitSet crownVerts = ( marginVerts & mesh.topology.getValidVerts() ) |
        MR::getIncidentVerts( mesh.topology, RealGingiva::unionOfPatches( underTooth ) );
    if ( hasVertsBelow( mesh, crownVerts, cutPlane ) )
        return MR::unexpected( "The base is above the margin of a tooth: its plane would cut through the crown" );

    const int faceCountBefore = mesh.topology.numValidFaces();
    const MR::VertBitSet marginVertsOnScan = marginVerts & mesh.topology.getValidVerts();
    MR::UndirectedEdgeBitSet cutEdges;
    // a vertex left a hair above the plane would make a sliver against the cut
    MR::trimWithPlane( mesh, { .plane = cutPlane, .eps = clearance * 0.5f }, { .outCutEdges = &cutEdges } );
    if ( auto kept = keepPieceWithMostMarginVerts( mesh, {}, marginVerts ); !kept )
        return kept;
    if ( ( marginVertsOnScan - mesh.topology.getValidVerts() ).any() )
        return MR::unexpected(
            "The base is above the gingiva between two teeth: its plane would part the scan in two" );
    if ( auto filled = fillHolesInPlane( mesh, cutEdges ); !filled )
        return filled;
    MR::duplicateMultiHoleVertices( mesh );
    Logs::info(
        "Zero stage gingiva: the scan cut by the base plane {:.2f} mm above the base, {} faces of {} left", clearance,
        mesh.topology.numValidFaces(), faceCountBefore );
    return {};
}

// The vertices on the base cut, which stands the clearance above the base ring's plane, and up to the clearance above
// it.
MR::VertBitSet findVertsOnBaseCut(
    const MR::Mesh& mesh, const DentalUtils::GingivaGeneratorParams& fakeGingivaParams, const float clearance )
{
    MR::Plane3f cutPlane = RealGingiva::makeBasePlane( fakeGingivaParams );
    cutPlane.d += clearance;
    MR::VertBitSet onCut( mesh.topology.vertSize() );
    MR::BitSetParallelFor(
        mesh.topology.getValidVerts(),
        [&]( const MR::VertId v )
        {
            if ( cutPlane.distance( mesh.points[v] ) <= clearance )
                onCut.set( v );
        } );
    return onCut;
}

// The cut scan relaxed with its rims held: the cut edge and the patches by the inner vertices alone, the rest as given.
MR::Expected<void> relaxScanSurface(
    MR::Mesh& mesh, const DentalContainer<MR::FaceBitSet>& underTooth, const MR::VertBitSet& heldVerts,
    const int iterations, const MR::ProgressCallback& progress )
{
    if ( iterations <= 0 )
        return {};
    const MR::FaceBitSet scanFaces = mesh.topology.getValidFaces() - RealGingiva::unionOfPatches( underTooth );
    const MR::VertBitSet relaxedVerts = MR::getInnerVerts( mesh.topology, scanFaces ) - heldVerts;
    if ( !MR::relaxKeepVolume( mesh, { { .iterations = iterations, .region = &relaxedVerts } }, progress ) )
        return MR::unexpectedOperationCanceled();
    Logs::info(
        "Zero stage gingiva: the cut scan relaxed {} times over {} vertices", iterations, relaxedVerts.count() );
    return {};
}

// Packs the mesh and carries the patches and the given vertices over to its new ids.
MR::VertBitSet packAndRemap( MR::Mesh& mesh, DentalContainer<MR::FaceBitSet>& underTooth, const MR::VertBitSet& verts )
{
    const MR::VertBitSet liveVerts = verts & mesh.topology.getValidVerts();
    MR::FaceMap oldToNewFaces;
    MR::VertMap oldToNewVerts;
    mesh.pack( &oldToNewFaces, &oldToNewVerts );
    for ( auto patch : underTooth )
        *patch = patch->getMapping( oldToNewFaces, mesh.topology.faceSize() );
    return liveVerts.getMapping( oldToNewVerts, mesh.topology.vertSize() );
}

void fillMarkupRegions(
    const MR::Mesh& mesh, GingivaWallBuilder::WallResult&& wall, const DataModel::GingivaBasis& basis,
    const int interproximalOverlapHops, DataModel::RealGingivaMarkup& markup )
{
    markup.exportRegions.wall = std::move( wall.wall );
    markup.exportRegions.bottom = std::move( wall.bottom );
    markup.exportRegions.bottomBoundary = std::move( wall.bottomBoundary );

    markup.exportRegions.crown |= RealGingiva::unionOfPatches( markup.underTooth );
    markup.exportRegions.interproximal =
        computeInterproximalFaces( mesh.topology, markup.underTooth, interproximalOverlapHops );

    markup.deformable = mesh.topology.getValidFaces() - markup.exportRegions.wall - markup.exportRegions.bottom;

    const MR::VertBitSet bottomVerts = MR::getIncidentVerts( mesh.topology, markup.exportRegions.bottom );
    if ( const MR::VertId anyBottomVert = bottomVerts.find_first() )
        markup.bottomOcclusalLevel = MR::dot( basis.occlusalDir.normalized(), mesh.points[anyBottomVert] );
}

MR::Expected<void> standWallAndMark(
    MR::Mesh& mesh, DentalContainer<MR::FaceBitSet> underTooth, const MR::VertBitSet& wallSeeds,
    const RealGingiva::ZeroStageWallInput& wallInput, const DataModel::GingivaBasis& basis,
    const int interproximalOverlapHops, const float socketRadius, RealGingiva::ZeroStageResult& result )
{
    auto stood = RealGingiva::standWall( mesh, wallSeeds, wallInput );
    if ( !stood )
        return MR::unexpected( stood.error() );
    DataModel::RealGingivaMarkup& markup = result.markup;
    markup = {};
    markup.underTooth = std::move( underTooth );
    fillMarkupRegions( mesh, std::move( stood->wall ), basis, interproximalOverlapHops, markup );
    markup.toothSockets = RealGingiva::computeToothSockets( mesh, markup, socketRadius );
    result.automaticBaseShift = stood->automaticBaseShift;
    result.baseRing = std::move( stood->baseRing );
    return {};
}

DataModel::DeformerParams::Cleanup findCrossingCleanup(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType );
    return realGingiva ? realGingiva->getDeformerParams().cleanup : DataModel::loadDeformerParams().cleanup;
}

DentalContainer<const MR::Mesh*> collectToothMeshes( const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth )
{
    DentalContainer<const MR::Mesh*> toothMeshes;
    for ( const auto tooth : teeth )
    {
        if ( const MR::Mesh* toothMesh = tooth.value()->meshPtr() )
            toothMeshes[tooth.id()] = toothMesh;
    }
    return toothMeshes;
}

} // namespace

namespace RealGingiva
{

MR::Expected<ZeroStageResult> buildZeroStageGingiva( const ZeroStageInput& input )
{
    if ( input.trimlineKeyVerts.size() < 3 )
        return MR::unexpected(
            fmt::format(
                "Zero stage gingiva needs at least three trimline points, got {}", input.trimlineKeyVerts.size() ) );

    ZeroStageResult result;
    result.mesh = input.gingivaScanMesh;
    MR::Mesh& mesh = result.mesh;
    DataModel::RealGingivaMarkup& markup = result.markup;

    MR::VertBitSet allMarginVerts( mesh.topology.vertSize() );
    for ( const auto ring : input.marginVerts )
        allMarginVerts |= *ring;

    auto prepared = prepareScan( input, mesh, allMarginVerts, MR::subprogress( input.progress, 0.f, 0.6f ) );
    if ( !prepared )
        return MR::unexpected( prepared.error() );
    if ( auto cut = cutAlongTrimline( input, mesh, allMarginVerts, *prepared ); !cut )
        return MR::unexpected( cut.error() );
    closeCutBoundary( mesh, prepared->trimlineKeyVerts, input.params.underTooth );
    if ( auto cutUnderBase = cutBelowBase(
             mesh, prepared->underTooth, allMarginVerts, input.fakeGingivaParams, input.params.wall.baseCutClearance );
         !cutUnderBase )
        return MR::unexpected( cutUnderBase.error() );
    const MR::VertBitSet heldByRelax = allMarginVerts | prepared->bridgeVerts |
        findVertsOnBaseCut( mesh, input.fakeGingivaParams, input.params.wall.baseCutClearance );
    if ( auto relaxed = relaxScanSurface(
             mesh, prepared->underTooth, heldByRelax, input.params.surfaceRelaxIterations,
             MR::subprogress( input.progress, 0.6f, 0.75f ) );
         !relaxed )
        return MR::unexpected( relaxed.error() );
    if ( !MR::reportProgress( input.progress, 0.75f ) )
        return MR::unexpectedOperationCanceled();

    result.wallSeeds = packAndRemap( mesh, prepared->underTooth, allMarginVerts | prepared->bridgeVerts );
    const auto stood = standWallAndMark(
        mesh, std::move( prepared->underTooth ), result.wallSeeds,
        { .toothMargins = input.toothMargins,
          .toothXfs = input.toothXfs,
          .arch = input.arch,
          .toothOrdering = input.toothOrdering,
          .fakeGingivaParams = input.fakeGingivaParams,
          .params = input.params.wall,
          .toothMeshes = input.toothMeshes },
        input.basis, input.params.interproximalOverlapHops, input.params.socketRadius, result );
    if ( !stood )
        return MR::unexpected( stood.error() );
    refineBottom( result );
    fixZeroStageDegeneracies( result );
    smoothZeroStageSpikes( mesh, markup, input.params.spikes );
    relayFoldedPatches( result, input.params.underTooth );
    relaxZeroStageSelfIntersections( result );
    cutOutZeroStageCrossings( result, input );

    Logs::info(
        "Zero stage gingiva built: {} faces, {} teeth patches, crown {}, deformable {}, wall {}, bottom {}",
        mesh.topology.numValidFaces(), markup.underTooth.count(), markup.exportRegions.crown.count(),
        markup.deformable.count(), markup.exportRegions.wall.count(), markup.exportRegions.bottom.count() );
    logZeroStageTopology( mesh, markup, input.params.spikes.minSumAngleDeg );
    if ( !MR::reportProgress( input.progress, 1.f ) )
        return MR::unexpectedOperationCanceled();
    return result;
}

MR::Expected<DataModel::RealGingivaGeometry> buildZeroStageGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const InitialTrimline& trimline,
    const ZeroStageParams& params, const MR::ProgressCallback& progress )
{
    const auto gingivaScan = DataModel::getGingivaScan( jawPair, jawType );
    if ( !gingivaScan || !gingivaScan->meshPtr() )
        return MR::unexpected(
            fmt::format( "The {} jaw has no gingiva scan to build the gingiva from", toString( jawType ) ) );
    // the line, the margins and the saddles take the scan's vertices as they are in the jaw's frame
    if ( gingivaScan->xf() != MR::AffineXf3f{} )
        return MR::unexpected(
            fmt::format( "The gingiva scan of the {} jaw is moved off the jaw's frame", toString( jawType ) ) );

    const FakeGingivaGeneratorParams fakeGingivaOfJaw = SI::getFakeGingivaParamsOfJaw( jawPair, jawType );
    const DataModel::GingivaBaseSettings gingivaBase = SI::getGingivaBaseOfJaw( jawPair, jawType );
    DataModel::RealGingivaGeometry geometry;
    geometry.basis = SI::makeGingivaBasis( gingivaBase );

    const auto teeth = DataModel::getTeeth( jawPair, jawType, DataModel::ExactToothType::Any );
    for ( const auto tooth : teeth )
        geometry.zeroStageToothXfs[tooth.id()] = DataModel::calcToothStageTransform( jawPair, tooth.id(), 0 );
    const DentalContainer<const MR::Mesh*> toothMeshes = collectToothMeshes( teeth );
    const DentalContainer<MR::Contour3f> toothMargins = SI::calculateMargins( teeth );

    const auto arch = DataModel::getArch( jawPair, jawType );
    const std::shared_ptr<IArchForm> archForm = arch ? arch->getArchForm() : nullptr;
    const DentalUtils::GingivaGeneratorParams fakeGingivaParams =
        SI::toGingivaGeneratorParams( fakeGingivaOfJaw, gingivaBase );

    auto zeroStage = buildZeroStageGingiva(
        { .gingivaScanMesh = *gingivaScan->meshPtr(),
          .marginVerts = trimline.marginVerts,
          .trimlineKeyVerts = trimline.keyVerts,
          .basis = geometry.basis,
          .toothMargins = toothMargins,
          .toothXfs = geometry.zeroStageToothXfs,
          .arch = archForm.get(),
          .toothOrdering = MLHelpers::getConfig<ArchPointOrdering, "technical.Gingiva.marginOrdering">(),
          .fakeGingivaParams = fakeGingivaParams,
          .params = params,
          .terminalCaps = trimline.terminalCaps,
          .toothMeshes = &toothMeshes,
          .crossingCleanup = findCrossingCleanup( jawPair, jawType ),
          .progress = progress } );
    if ( !zeroStage )
        return MR::unexpected( zeroStage.error() );
    geometry.zeroStageMesh = std::move( zeroStage->mesh );
    geometry.markup = std::move( zeroStage->markup );
    geometry.wallSeeds = std::move( zeroStage->wallSeeds );
    geometry.params = params;
    geometry.trimline = makeSavedTrimline( *gingivaScan->meshPtr(), trimline );
    geometry.automaticBaseShift = zeroStage->automaticBaseShift;
    geometry.baseRing = std::move( zeroStage->baseRing );
    return geometry;
}

MR::Expected<ZeroStageResult> rebuildZeroStageWall(
    MR::Mesh zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const MR::VertBitSet& wallSeeds,
    const ZeroStageWallInput& wallInput, const DataModel::GingivaBasis& basis, const int interproximalOverlapHops,
    const float socketRadius )
{
    ZeroStageResult result;
    MR::Mesh& mesh = result.mesh;
    mesh = std::move( zeroStageMesh );
    DentalContainer<MR::FaceBitSet> underTooth = markup.underTooth;
    mesh.topology.deleteFaces( markup.exportRegions.wall | markup.exportRegions.bottom );
    const MR::VertBitSet seedVerts = wallSeeds.any()
        ? wallSeeds
        : MR::getRegionBoundaryVerts( mesh.topology, RealGingiva::unionOfPatches( underTooth ) );
    if ( auto cutUnderBase = cutBelowBase(
             mesh, underTooth, seedVerts, wallInput.fakeGingivaParams, wallInput.params.baseCutClearance );
         !cutUnderBase )
        return MR::unexpected( cutUnderBase.error() );
    // the wall came last and its elements lie past the scan's, so packing gives an uncut scan its ids from before it
    result.wallSeeds = packAndRemap( mesh, underTooth, seedVerts );
    const auto stood = standWallAndMark(
        mesh, std::move( underTooth ), result.wallSeeds, wallInput, basis, interproximalOverlapHops, socketRadius,
        result );
    if ( !stood )
        return MR::unexpected( stood.error() );
    refineBottom( result );
    Logs::info(
        "Zero stage wall rebuilt: {} faces, wall {}, bottom {}", mesh.topology.numValidFaces(),
        result.markup.exportRegions.wall.count(), result.markup.exportRegions.bottom.count() );
    return result;
}

MR::Expected<DataModel::RealGingivaGeometry> rebuildZeroStageWall(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType );
    const auto zeroStage = realGingiva ? realGingiva->getZeroStage() : nullptr;
    if ( !zeroStage || !zeroStage->meshPtr() )
        return MR::unexpected( fmt::format( "The {} jaw has no real gingiva built", toString( jawType ) ) );
    // a copy: this runs on a worker, and an undo may give the zero stage other params meanwhile
    const ZeroStageParams params = zeroStage->getParams();

    const FakeGingivaGeneratorParams fakeGingivaOfJaw = SI::getFakeGingivaParamsOfJaw( jawPair, jawType );
    const DataModel::GingivaBaseSettings gingivaBase = SI::getGingivaBaseOfJaw( jawPair, jawType );
    DataModel::RealGingivaGeometry geometry;
    geometry.basis = SI::makeGingivaBasis( gingivaBase );
    geometry.zeroStageToothXfs = zeroStage->getToothXfs();
    geometry.params = params;
    geometry.trimline = zeroStage->getTrimline();
    geometry.automaticBaseShift = zeroStage->getAutomaticBaseShift();

    const auto teeth = DataModel::getTeeth( jawPair, jawType, DataModel::ExactToothType::Any );
    const DentalContainer<MR::Contour3f> toothMargins = SI::calculateMargins( teeth );
    const DentalContainer<const MR::Mesh*> toothMeshes = collectToothMeshes( teeth );
    const auto arch = DataModel::getArch( jawPair, jawType );
    const std::shared_ptr<IArchForm> archForm = arch ? arch->getArchForm() : nullptr;
    const DentalUtils::GingivaGeneratorParams fakeGingivaParams =
        SI::toGingivaGeneratorParams( fakeGingivaOfJaw, gingivaBase );

    auto rebuilt = rebuildZeroStageWall(
        *zeroStage->meshPtr(), zeroStage->getMarkup(), zeroStage->getWallSeeds(),
        { .toothMargins = toothMargins,
          .toothXfs = geometry.zeroStageToothXfs,
          .arch = archForm.get(),
          .toothOrdering = MLHelpers::getConfig<ArchPointOrdering, "technical.Gingiva.marginOrdering">(),
          .fakeGingivaParams = fakeGingivaParams,
          .params = params.wall,
          .toothMeshes = &toothMeshes,
          .automaticBaseShift = geometry.automaticBaseShift.value_or( 0.f ) },
        geometry.basis, params.interproximalOverlapHops, params.socketRadius );
    if ( !rebuilt )
        return MR::unexpected( rebuilt.error() );
    logZeroStageTopology( rebuilt->mesh, rebuilt->markup, params.spikes.minSumAngleDeg );
    geometry.zeroStageMesh = std::move( rebuilt->mesh );
    geometry.markup = std::move( rebuilt->markup );
    geometry.wallSeeds = std::move( rebuilt->wallSeeds );
    // a zero stage saved before keeps its stages' base carried by the teeth, so a plan agreed on keeps its shape
    if ( zeroStage->getBaseRingLayout() )
        geometry.baseRing = std::move( rebuilt->baseRing );
    return geometry;
}

bool canBuildZeroStage( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const auto jaw = DataModel::getJaw( jawPair, jawType );
    const auto gingivaScan = DataModel::getGingivaScan( jawPair, jawType );
    return jaw && jaw->getGingivaType() != DataModel::GingivaType::FixedTrimLineGingiva && gingivaScan &&
        gingivaScan->meshPtr();
}

bool isBuiltAlongAnotherLine( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType );
    const auto zeroStage = realGingiva ? realGingiva->getZeroStage() : nullptr;
    // a zero stage that does not know its line is taken as built along the saved one
    return zeroStage && zeroStage->getTrimline() &&
        zeroStage->getTrimline() != DataModel::getRealGingivaTrimline( jawPair, jawType );
}

bool needsZeroStage( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    return canBuildZeroStage( jawPair, jawType ) && !DataModel::hasZeroStageGingiva( jawPair, jawType );
}

std::vector<JawType> jawsNeedingZeroStage( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    std::vector<JawType> jawTypes;
    for ( const JawType jawType : DataModel::getJawTypes( jawPair ) )
        if ( needsZeroStage( jawPair, jawType ) )
            jawTypes.push_back( jawType );
    return jawTypes;
}

std::map<JawType, DataModel::RealGingivaTrimline> collectSavedTrimlines(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<JawType>& jawTypes )
{
    std::map<JawType, DataModel::RealGingivaTrimline> savedTrimlines;
    for ( const JawType jawType : jawTypes )
        if ( auto savedTrimline = DataModel::getRealGingivaTrimline( jawPair, jawType ) )
            savedTrimlines.emplace( jawType, std::move( *savedTrimline ) );
    return savedTrimlines;
}

MR::Expected<InitialTrimline> layOutLine(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DataModel::RealGingivaTrimline* savedTrimline, const InitialTrimlineParams& lineParams )
{
    return savedTrimline ? restoreTrimline( jawPair, jawType, *savedTrimline )
                         : buildInitialTrimline( jawPair, jawType, lineParams );
}

std::vector<BuiltJaw> buildZeroStages(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<JawType>& jawTypes,
    const std::map<JawType, InitialTrimline>& editedTrimlines,
    const std::map<JawType, DataModel::RealGingivaTrimline>& savedTrimlines, const InitialTrimlineParams& lineParams,
    const ZeroStageParams& zeroStageParams, const MR::ProgressCallback& progressCb )
{
    std::vector<BuiltJaw> builtJaws;
    const float jawShare = 1.f / float( jawTypes.size() );
    for ( size_t i = 0; i < jawTypes.size(); ++i )
    {
        const JawType jawType = jawTypes[i];
        MR::Expected<InitialTrimline> trimline;
        if ( const auto editedIt = editedTrimlines.find( jawType ); editedIt != editedTrimlines.end() )
        {
            trimline = editedIt->second;
        }
        else
        {
            const auto savedIt = savedTrimlines.find( jawType );
            trimline = layOutLine(
                jawPair, jawType, savedIt != savedTrimlines.end() ? &savedIt->second : nullptr, lineParams );
        }

        BuiltJaw& builtJaw = builtJaws.emplace_back( BuiltJaw{ .jawType = jawType } );
        if ( trimline )
        {
            builtJaw.geometry = buildZeroStageGingiva(
                jawPair, jawType, *trimline, zeroStageParams,
                MR::subprogress( progressCb, float( i ) * jawShare, float( i + 1 ) * jawShare ) );
            builtJaw.trimline = std::move( *trimline );
        }
        else
        {
            builtJaw.geometry = MR::unexpected( std::move( trimline.error() ) );
        }
        if ( !MR::reportProgress( progressCb, float( i + 1 ) * jawShare ) )
            break;
    }
    return builtJaws;
}

} // namespace RealGingiva
