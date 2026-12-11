#include "CrownPatches.h"

#include "Utils/FatalErrors.h"

#include "MRMesh/MRFillHoleNicely.h"
#include "MRMesh/MRMeshMetrics.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRPointsProject.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"

#include <algorithm>

namespace
{

// The teeth whose margin rings make up the hole: more than one where crowns touched on the jaw scan.
std::vector<ToothID> teethOfHole(
    const MR::MeshTopology& topology, const MR::EdgeLoop& hole, const DentalContainer<MR::VertBitSet>& marginVerts )
{
    MR::VertBitSet holeVerts( topology.vertSize() );
    for ( const MR::EdgeId e : hole )
        holeVerts.set( topology.org( e ) );

    std::vector<ToothID> teeth;
    for ( const auto ring : marginVerts )
        if ( ( holeVerts & *ring ).any() )
            teeth.push_back( ring.id() );
    return teeth;
}

size_t findClosestRingIndex( const std::vector<MR::PointCloud>& ringClouds, const MR::Vector3f& point )
{
    size_t closestRing = 0;
    float closestDistanceSq = FLT_MAX;
    for ( size_t i = 0; i < ringClouds.size(); ++i )
    {
        const float distanceSq = RealGingiva::distanceSqToRing( ringClouds[i], point );
        if ( distanceSq < closestDistanceSq )
        {
            closestDistanceSq = distanceSq;
            closestRing = i;
        }
    }
    return closestRing;
}

// A deformer holds the ring of one tooth, so a patch closing a hole of several is split by the closest ring.
void splitPatchBetweenTeeth(
    const MR::Mesh& mesh, const MR::FaceBitSet& patchFaces, const std::vector<ToothID>& teeth,
    const DentalContainer<MR::VertBitSet>& marginVerts, DentalContainer<MR::FaceBitSet>& underTooth )
{
    if ( teeth.size() == 1 )
    {
        underTooth[teeth.front()] |= patchFaces;
        return;
    }
    const std::vector<MR::PointCloud> ringClouds = RealGingiva::makeRingClouds( mesh, teeth, marginVerts );
    std::vector<MR::FaceId> faces;
    faces.reserve( patchFaces.count() );
    for ( const MR::FaceId f : patchFaces )
        faces.push_back( f );
    std::vector<size_t> closestRing( faces.size() );
    MR::ParallelFor(
        faces,
        [&]( const size_t i ) { closestRing[i] = findClosestRingIndex( ringClouds, mesh.triCenter( faces[i] ) ); } );
    for ( size_t i = 0; i < faces.size(); ++i )
        underTooth[teeth[closestRing[i]]].autoResizeSet( faces[i] );
}

// Closes the hole and splits the new faces; the hole's edges are never flipped, so the patch keeps the hole's outline.
MR::FaceBitSet fillPatchNicely( MR::Mesh& mesh, const MR::EdgeLoop& hole, const RealGingiva::UnderToothParams& params )
{
    // the hole's edges may split, though: a long one left whole gathers fans of slivers from every split around it
    MR::UndirectedEdgeBitSet ringEdges;
    for ( const MR::EdgeId e : hole )
        ringEdges.autoResizeSet( e.undirected() );
    MR::FillHoleNicelySettings fillSettings;
    fillSettings.triangulateParams.metric = RealGingiva::makeFillMetric( mesh, hole.front(), params.fillMetric );
    fillSettings.smoothCurvature = params.smoothing != RealGingiva::UnderToothSmoothing::RelaxOnly;
    fillSettings.triangulateOnly = params.maxEdgeLen <= 0.f;
    fillSettings.subdivideSettings.maxEdgeLen = params.maxEdgeLen;
    fillSettings.subdivideSettings.maxEdgeSplits = params.maxEdgeSplits;
    fillSettings.subdivideSettings.notFlippable = &ringEdges;
    return MR::fillHoleNicely( mesh, hole.front(), fillSettings );
}

bool holeTouchesAnyOf( const MR::MeshTopology& topology, const MR::EdgeLoop& hole, const MR::VertBitSet& verts )
{
    return std::ranges::any_of( hole, [&]( const MR::EdgeId e ) { return verts.test( topology.org( e ) ); } );
}

bool holeRunsThroughTwoInARow( const MR::MeshTopology& topology, const MR::EdgeLoop& hole, const MR::VertBitSet& verts )
{
    return std::ranges::any_of(
        hole,
        [&]( const MR::EdgeId e ) { return verts.test( topology.org( e ) ) && verts.test( topology.dest( e ) ); } );
}

bool isHoleAlongOpening(
    const MR::MeshTopology& topology, const MR::EdgeLoop& hole, const RealGingiva::ScanOpening& opening )
{
    // a crown hole may keep one vertex the drop bared next to its ring, never two in a row or one of the rim
    return holeRunsThroughTwoInARow( topology, hole, opening.verts ) ||
        holeTouchesAnyOf( topology, hole, opening.cutRimVerts );
}

} // namespace

namespace RealGingiva
{

std::vector<MR::PointCloud> makeRingClouds(
    const MR::Mesh& mesh, const std::vector<ToothID>& teeth, const DentalContainer<MR::VertBitSet>& marginVerts )
{
    std::vector<MR::PointCloud> ringClouds( teeth.size() );
    for ( size_t i = 0; i < teeth.size(); ++i )
    {
        for ( const MR::VertId v : marginVerts[teeth[i]] )
            if ( mesh.topology.hasVert( v ) )
                ringClouds[i].addPoint( mesh.points[v] );
        // built here and not by the first of the threads that search it
        (void)ringClouds[i].getAABBTree();
    }
    return ringClouds;
}

float distanceSqToRing( const MR::PointCloud& ringCloud, const MR::Vector3f& point )
{
    const MR::PointsProjectionResult projection = MR::findProjectionOnPoints( point, ringCloud );
    return projection.vId ? projection.distSq : FLT_MAX;
}

std::vector<MR::EdgeLoop> findHolesClearOf( const MR::MeshTopology& topology, const MR::VertBitSet& avoidedVerts )
{
    std::vector<MR::EdgeLoop> holes = MR::findRightBoundary( topology );
    std::erase_if(
        holes, [&]( const MR::EdgeLoop& hole ) { return holeTouchesAnyOf( topology, hole, avoidedVerts ); } );
    return holes;
}

std::vector<MR::EdgeLoop> findHolesOffTheOpening( const MR::MeshTopology& topology, const ScanOpening& opening )
{
    std::vector<MR::EdgeLoop> holes = MR::findRightBoundary( topology );
    std::erase_if( holes, [&]( const MR::EdgeLoop& hole ) { return isHoleAlongOpening( topology, hole, opening ); } );
    return holes;
}

MR::FillHoleMetric makeFillMetric( const MR::Mesh& mesh, const MR::EdgeId holeEdge, const UnderToothFillMetric metric )
{
    switch ( metric )
    {
    case UnderToothFillMetric::Circumscribed:
        return MR::getCircumscribedMetric( mesh );
    case UnderToothFillMetric::Universal:
        return MR::getUniversalMetric( mesh );
    case UnderToothFillMetric::ComplexFill:
        return MR::getComplexFillMetric( mesh, holeEdge );
    case UnderToothFillMetric::MaxDihedral:
        return MR::getMaxDihedralAngleMetric( mesh );
    }
    MLHelpers::fatalError( "Unknown under-tooth fill metric" );
}

void smoothRegion( MR::Mesh& mesh, const MR::VertBitSet& region, const bool harmonic, const int relaxIterations )
{
    if ( region.none() || relaxIterations <= 0 )
        return;
    smoothRegion( mesh.topology, mesh.points, region, harmonic, relaxIterations );
    mesh.invalidateCaches();
}

void smoothRegion(
    const MR::MeshTopology& topology, MR::VertCoords& points, const MR::VertBitSet& region, const bool harmonic,
    const int relaxIterations )
{
    if ( region.none() || relaxIterations <= 0 )
        return;
    // cotan weights blow up on the slivers a fill leaves and throw the patch out in needles
    if ( harmonic )
        pullMembrane( topology, points, region );
    MR::MeshRelaxParams relaxParams;
    relaxParams.iterations = relaxIterations;
    relaxParams.region = &region;
    MR::relax( topology, points, relaxParams );
}

void pullMembrane( const MR::MeshTopology& topology, MR::VertCoords& points, const MR::VertBitSet& region )
{
    // a smooth boundary squares the system, and over a large fill its factorization takes seconds
    MR::positionVertsSmoothlySharpBd( topology, points, { .region = &region } );
}

MR::FaceBitSet unionOfPatches( const DentalContainer<MR::FaceBitSet>& underTooth )
{
    MR::FaceBitSet allPatches;
    for ( const auto patch : underTooth )
        allPatches |= *patch;
    return allPatches;
}

bool isFaceTurned(
    const MR::Vector3f& dirDblAreaBefore, const MR::Vector3f& dirDblArea, const float minTurnCos,
    const float minJudgedDoubleArea )
{
    const float doubleAreaBefore = dirDblAreaBefore.length();
    return doubleAreaBefore > minJudgedDoubleArea &&
        MR::dot( dirDblAreaBefore, dirDblArea ) <= minTurnCos * doubleAreaBefore * dirDblArea.length();
}

// Before the cut: where the gingiva behind a molar is one triangle wide, the cut would join the crown hole it passes.
MR::Expected<DentalContainer<MR::FaceBitSet>> fillCrownHoles(
    MR::Mesh& mesh, const DentalContainer<MR::VertBitSet>& marginVerts, const ScanOpening& opening,
    const MR::VertBitSet& saddleVerts, const UnderToothParams& params )
{
    DentalContainer<MR::FaceBitSet> underTooth;
    size_t closedHoleCount = 0;
    // the edge of the scan dropped behind a terminal tooth is no crown's; filling one hole leaves the others alone
    for ( const MR::EdgeLoop& hole : findHolesOffTheOpening( mesh.topology, opening ) )
    {
        const std::vector<ToothID> teeth = teethOfHole( mesh.topology, hole, marginVerts );
        // the rim of the scan and its own holes
        if ( teeth.empty() )
            continue;

        const MR::FaceBitSet patchFaces = fillPatchNicely( mesh, hole, params );
        if ( patchFaces.none() )
            return MR::unexpected(
                fmt::format( "Failed to close the gingiva under tooth {}", toString( teeth.front() ) ) );

        splitPatchBetweenTeeth( mesh, patchFaces, teeth, marginVerts, underTooth );
        ++closedHoleCount;
    }

    if ( underTooth.empty() )
        return MR::unexpected( "No hole of the gingiva scan is made of a crown margin" );

    const MR::FaceBitSet allPatches = unionOfPatches( underTooth );
    Logs::info(
        "Zero stage gingiva: {} crown holes closed under {} teeth with {} faces", closedHoleCount, underTooth.count(),
        allPatches.count() );
    // the saddles stay where they were hung: they lie inside the union of the patches, between two of them
    smoothRegion(
        mesh, MR::getInnerVerts( mesh.topology, allPatches ) - saddleVerts,
        params.smoothing == UnderToothSmoothing::Harmonic, params.relaxIterations );

    return underTooth;
}

// Holes of the scan itself the line left inside; the boundary through the line's points is the cut the wall grows from.
void fillHolesOffTheCut(
    MR::Mesh& mesh, const std::vector<MR::VertId>& trimlineKeyVerts, const UnderToothParams& params )
{
    MR::VertBitSet keyVerts( mesh.topology.vertSize() );
    for ( const MR::VertId v : trimlineKeyVerts )
        if ( v < keyVerts.size() )
            keyVerts.set( v );
    MR::FaceBitSet patches;
    for ( const MR::EdgeLoop& hole : findHolesClearOf( mesh.topology, keyVerts ) )
        patches |= fillPatchNicely( mesh, hole, params );
    if ( patches.none() )
        return;
    smoothRegion(
        mesh, MR::getInnerVerts( mesh.topology, patches ), params.smoothing == UnderToothSmoothing::Harmonic,
        params.relaxIterations );
    Logs::info( "Zero stage gingiva: holes of the scan inside the trimline closed with {} faces", patches.count() );
}

} // namespace RealGingiva
