#include "MarginRings.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRDirMax.h"
#include "MRMesh/MRQuaternion.h"
#include "MRMesh/MRRegionBoundary.h"

#include <magic_enum/magic_enum.hpp>

namespace
{

using RealGingiva::GapBlend;
using RealGingiva::MarginRing;
using RealGingiva::RingMotion;

// a vertex two rings share (a bridge end, a crown contact) would be pinned to one tooth or both and cling to it
void releaseSharedVerts( std::vector<MarginRing>& rings, const size_t vertSize )
{
    std::vector<int> ringCount( vertSize, 0 );
    for ( const MarginRing& ring : rings )
        for ( const MR::VertId v : ring.verts )
            ++ringCount[v];
    for ( MarginRing& ring : rings )
    {
        const size_t vertCountBefore = ring.verts.size();
        std::erase_if( ring.verts, [&ringCount]( const MR::VertId v ) { return ringCount[v] > 1; } );
        if ( ring.verts.size() != vertCountBefore )
            Logs::info(
                "Real gingiva: {} vertices of the ring of tooth {} are shared with another ring and left to the deformer",
                vertCountBefore - ring.verts.size(), toString( ring.tooth ) );
        if ( ring.verts.empty() )
            Logs::warn(
                "Real gingiva: the whole ring of tooth {} is shared, the tooth carries no ring",
                toString( ring.tooth ) );
    }
    std::erase_if( rings, []( const MarginRing& ring ) { return ring.verts.empty(); } );
}

MR::Vector3f ringCenter( const MR::VertCoords& points, const MarginRing& ring )
{
    MR::Vector3f center;
    for ( const MR::VertId v : ring.verts )
        center += points[v];
    return ring.verts.empty() ? center : center / float( ring.verts.size() );
}

std::vector<MR::Vector3f> computeRingCenters( const MR::VertCoords& points, const std::vector<MarginRing>& rings )
{
    std::vector<MR::Vector3f> ringCenters( rings.size() );
    for ( size_t ringIdx = 0; ringIdx < rings.size(); ++ringIdx )
        ringCenters[ringIdx] = ringCenter( points, rings[ringIdx] );
    return ringCenters;
}

float ringReachAlong(
    const MR::VertCoords& points, const MarginRing& ring, const MR::Vector3f& axis, const bool furthest )
{
    float reach = furthest ? -FLT_MAX : FLT_MAX;
    for ( const MR::VertId v : ring.verts )
        reach =
            furthest ? std::max( reach, MR::dot( points[v], axis ) ) : std::min( reach, MR::dot( points[v], axis ) );
    return reach;
}

float secondWeightAt( const GapBlend& gapBlend, const MR::Vector3f& zeroStagePoint )
{
    const float gapLength = std::max( gapBlend.gapEnd - gapBlend.gapStart, 1e-6f );
    return std::clamp( ( MR::dot( zeroStagePoint, gapBlend.axis ) - gapBlend.gapStart ) / gapLength, 0.f, 1.f );
}

MR::AffineXf3f blendAt( const GapBlend& gapBlend, const MR::Vector3f& zeroStagePoint )
{
    return MR::Quaternionf::slerp(
        gapBlend.firstMotion, gapBlend.secondMotion, secondWeightAt( gapBlend, zeroStagePoint ), zeroStagePoint );
}

GapBlend makeGapBlend(
    const std::vector<MarginRing>& rings, const MR::VertCoords& zeroStagePoints,
    const std::vector<MR::Vector3f>& ringCenters, const std::vector<RingMotion>& motions, const size_t firstRingIdx,
    const size_t secondRingIdx )
{
    GapBlend gapBlend;
    gapBlend.firstMotion = motions[firstRingIdx].zeroToTarget;
    gapBlend.secondMotion = motions[secondRingIdx].zeroToTarget;
    gapBlend.axis = ( ringCenters[secondRingIdx] - ringCenters[firstRingIdx] ).normalized();
    gapBlend.gapStart = ringReachAlong( zeroStagePoints, rings[firstRingIdx], gapBlend.axis, true );
    gapBlend.gapEnd = ringReachAlong( zeroStagePoints, rings[secondRingIdx], gapBlend.axis, false );
    // crowns that overlap along the arch leave no gap between their rings: blend from centre to centre instead
    if ( gapBlend.gapEnd <= gapBlend.gapStart )
    {
        gapBlend.gapStart = MR::dot( ringCenters[firstRingIdx], gapBlend.axis );
        gapBlend.gapEnd = MR::dot( ringCenters[secondRingIdx], gapBlend.axis );
    }
    return gapBlend;
}

std::optional<size_t> findNearestPresentRing(
    const std::vector<MR::Vector3f>& ringCenters, const std::vector<bool>& present, const MR::Vector3f& center,
    const std::optional<MR::Vector3f>& awayFrom )
{
    std::optional<size_t> nearestRingIdx;
    for ( size_t ringIdx = 0; ringIdx < ringCenters.size(); ++ringIdx )
    {
        const MR::Vector3f towardsRing = ringCenters[ringIdx] - center;
        if ( !present[ringIdx] || ( awayFrom && MR::dot( towardsRing, *awayFrom ) >= 0.f ) )
            continue;
        if ( !nearestRingIdx || towardsRing.lengthSq() < ( ringCenters[*nearestRingIdx] - center ).lengthSq() )
            nearestRingIdx = ringIdx;
    }
    return nearestRingIdx;
}

void followNeighbours(
    const size_t ringIdx, const std::vector<MarginRing>& rings, const MR::VertCoords& zeroStagePoints,
    const std::vector<MR::Vector3f>& ringCenters, const std::vector<bool>& present, std::vector<RingMotion>& motions )
{
    const MR::Vector3f& center = ringCenters[ringIdx];
    const std::optional<size_t> nearestRingIdx = findNearestPresentRing( ringCenters, present, center, std::nullopt );
    if ( !nearestRingIdx )
        return;
    const std::optional<size_t> otherSideRingIdx =
        findNearestPresentRing( ringCenters, present, center, ringCenters[*nearestRingIdx] - center );

    RingMotion& motion = motions[ringIdx];
    motion.zeroToTarget = motions[*nearestRingIdx].zeroToTarget;
    if ( otherSideRingIdx )
    {
        motion.gapBlend =
            makeGapBlend( rings, zeroStagePoints, ringCenters, motions, *nearestRingIdx, *otherSideRingIdx );
        motion.zeroToTarget = blendAt( *motion.gapBlend, center );
    }
    motion.moves = motions[*nearestRingIdx].moves || ( otherSideRingIdx && motions[*otherSideRingIdx].moves );
}

std::vector<const MarginRing*> findDistalPairOfQuadrant(
    const std::vector<MarginRing>& rings, const JawQuadrant quadrant )
{
    std::vector<const MarginRing*> quadrantRings;
    for ( const MarginRing& ring : rings )
        if ( ring.tooth.quadrant() == quadrant && !ring.verts.empty() )
            quadrantRings.push_back( &ring );

    std::ranges::sort(
        quadrantRings, []( const MarginRing* first, const MarginRing* second )
        { return first->tooth.number() > second->tooth.number(); } );
    if ( quadrantRings.size() > 2 )
        quadrantRings.resize( 2 );
    return quadrantRings;
}

std::optional<float> findDistalAnchorStart(
    const MR::Mesh& zeroStageMesh, const MR::VertBitSet& deformableVerts, const MarginRing& lastRing,
    const MR::Vector3f& lastRingCenter, const MR::Vector3f& distalDir, const float distalOffset )
{
    float ringReach = 0.f;
    for ( const MR::VertId v : lastRing.verts )
        ringReach = std::max( ringReach, MR::dot( zeroStageMesh.points[v] - lastRingCenter, distalDir ) );
    const MR::VertId scanEndVert = MR::findDirMax( distalDir, MR::MeshVertPart( zeroStageMesh, &deformableVerts ) );
    const float scanReach =
        scanEndVert ? MR::dot( zeroStageMesh.points[scanEndVert] - lastRingCenter, distalDir ) : 0.f;
    if ( scanReach <= ringReach )
        return std::nullopt;
    return std::min( ringReach + std::max( distalOffset, 0.f ), 0.5f * ( ringReach + scanReach ) );
}

MR::Vector3f projectOnOcclusalPlane( const MR::Vector3f& vector, const MR::Vector3f& occlusalDir )
{
    return vector - occlusalDir * MR::dot( occlusalDir, vector );
}

// measured along the occlusal plane, so the line between two sides stands on the base as the distal cut does
MR::Vector<std::optional<size_t>, MR::VertId> findNearestRingOfVerts(
    const MR::Mesh& zeroStageMesh, const MR::VertBitSet& deformableVerts, const std::vector<MarginRing>& rings,
    const std::vector<MR::Vector3f>& ringCenters, const MR::Vector3f& occlusalDir )
{
    std::vector<MR::Vector3f> planarRingCenters( ringCenters.size() );
    std::vector<bool> nonEmptyRings( rings.size() );
    for ( size_t ringIdx = 0; ringIdx < rings.size(); ++ringIdx )
    {
        planarRingCenters[ringIdx] = projectOnOcclusalPlane( ringCenters[ringIdx], occlusalDir );
        nonEmptyRings[ringIdx] = !rings[ringIdx].verts.empty();
    }
    MR::Vector<std::optional<size_t>, MR::VertId> nearestRingOfVert( zeroStageMesh.topology.vertSize() );
    MR::BitSetParallelFor(
        deformableVerts,
        [&]( const MR::VertId v )
        {
            nearestRingOfVert[v] = findNearestPresentRing(
                planarRingCenters, nonEmptyRings, projectOnOcclusalPlane( zeroStageMesh.points[v], occlusalDir ),
                std::nullopt );
        } );
    return nearestRingOfVert;
}

MR::VertBitSet collectOwnSideVerts(
    const MR::VertBitSet& deformableVerts, const MR::Vector<std::optional<size_t>, MR::VertId>& nearestRingOfVert,
    const size_t lastRingIdx )
{
    MR::VertBitSet ownSideVerts( deformableVerts.size() );
    for ( const MR::VertId v : deformableVerts )
        if ( nearestRingOfVert[v] == lastRingIdx )
            ownSideVerts.set( v );
    return ownSideVerts;
}

} // namespace

namespace RealGingiva
{

MR::VertBitSet collectRingVerts( const MR::MeshTopology& zeroStageTopology, const std::vector<MarginRing>& rings )
{
    MR::VertBitSet ringVerts( zeroStageTopology.vertSize() );
    for ( const MarginRing& ring : rings )
        for ( const MR::VertId v : ring.verts )
            ringVerts.set( v );
    return ringVerts;
}

std::vector<MarginRing> collectMarginRings(
    const MR::MeshTopology& zeroStageTopology, const DentalContainer<MR::FaceBitSet>& underTooth )
{
    std::vector<MarginRing> rings;
    for ( const auto patch : underTooth )
    {
        const MR::EdgeLoops boundaries = MR::findLeftBoundary( zeroStageTopology, *patch );
        if ( boundaries.empty() )
        {
            Logs::warn( "Real gingiva: the patch under tooth {} has no margin ring", toString( patch.id() ) );
            continue;
        }
        // a scan defect may have split the patch: the largest ring is the margin, the rest are specks
        const MR::EdgeLoop& boundary = *std::ranges::max_element( boundaries, {}, &MR::EdgeLoop::size );

        MarginRing ring{ .tooth = patch.id() };
        ring.verts.reserve( boundary.size() );
        for ( const MR::EdgeId e : boundary )
            ring.verts.push_back( zeroStageTopology.org( e ) );
        rings.push_back( std::move( ring ) );
    }
    releaseSharedVerts( rings, zeroStageTopology.vertSize() );
    return rings;
}

MR::AffineXf3f RingMotion::xfAt( const MR::Vector3f& zeroStagePoint ) const
{
    return gapBlend ? blendAt( *gapBlend, zeroStagePoint ) : zeroToTarget;
}

MR::Vector3f RingMotion::apply( const MR::Vector3f& zeroStagePoint ) const
{
    return xfAt( zeroStagePoint )( zeroStagePoint );
}

MR::VertBitSet collectDistalAnchorVerts(
    const MR::Mesh& zeroStageMesh, const MR::VertBitSet& deformableVerts, const DataModel::GingivaBasis& basis,
    const std::vector<MarginRing>& rings, const float distalOffset )
{
    const MR::Vector3f occlusalDir = basis.occlusalDir.normalized();
    MR::VertBitSet anchors( zeroStageMesh.topology.vertSize() );
    const std::vector<MR::Vector3f> ringCenters = computeRingCenters( zeroStageMesh.points, rings );
    const MR::Vector<std::optional<size_t>, MR::VertId> nearestRingOfVert =
        findNearestRingOfVerts( zeroStageMesh, deformableVerts, rings, ringCenters, occlusalDir );

    for ( const JawQuadrant quadrant : magic_enum::enum_values<JawQuadrant>() )
    {
        const std::vector<const MarginRing*> distalPair = findDistalPairOfQuadrant( rings, quadrant );
        if ( distalPair.size() < 2 )
            continue;

        const size_t lastRingIdx = size_t( distalPair[0] - rings.data() );
        const MR::Vector3f& lastRingCenter = ringCenters[lastRingIdx];
        const MR::Vector3f& previousRingCenter = ringCenters[size_t( distalPair[1] - rings.data() )];
        // along the arch and across the occlusal plane, so the cut is a plane standing on the base
        MR::Vector3f distalDir = projectOnOcclusalPlane( lastRingCenter - previousRingCenter, occlusalDir );
        if ( distalDir.lengthSq() <= 0.f )
            continue;
        distalDir = distalDir.normalized();

        // past a gap the plane alone reaches across the arch, to the other side's gingiva and its last ring
        const MR::VertBitSet ownSideVerts = collectOwnSideVerts( deformableVerts, nearestRingOfVert, lastRingIdx );
        // a scan trimmed at the last ring leaves nothing behind it to hold
        const std::optional<float> anchorStart = findDistalAnchorStart(
            zeroStageMesh, ownSideVerts, *distalPair[0], lastRingCenter, distalDir, distalOffset );
        if ( !anchorStart )
            continue;
        MR::BitSetParallelFor(
            ownSideVerts,
            [&]( const MR::VertId v )
            {
                if ( MR::dot( zeroStageMesh.points[v] - lastRingCenter, distalDir ) > *anchorStart )
                    anchors.set( v );
            } );
    }
    return anchors;
}

std::vector<RingMotion> computeRingMotions(
    const std::vector<MarginRing>& rings, const DentalContainer<MR::AffineXf3f>& zeroStageToothXfs,
    const DentalContainer<MR::AffineXf3f>& targetToothXfs, const MR::VertCoords& zeroStagePoints )
{
    std::vector<RingMotion> motions( rings.size() );
    std::vector<bool> present( rings.size(), false );
    for ( size_t ringIdx = 0; ringIdx < rings.size(); ++ringIdx )
    {
        const MarginRing& ring = rings[ringIdx];
        RingMotion& motion = motions[ringIdx];
        motion.ring = &ring;
        motion.toothMissing = !zeroStageToothXfs.index()[ring.tooth] || !targetToothXfs.index()[ring.tooth];
        if ( motion.toothMissing )
            continue;
        present[ringIdx] = true;
        // the stored transforms, not their quotient, tell exactly that the tooth stays: the quotient rounds
        motion.moves = targetToothXfs[ring.tooth] != zeroStageToothXfs[ring.tooth];
        if ( motion.moves )
            motion.zeroToTarget = targetToothXfs[ring.tooth] * zeroStageToothXfs[ring.tooth].inverse();
    }
    if ( std::ranges::all_of( present, std::identity{} ) )
        return motions;

    const std::vector<MR::Vector3f> ringCenters = computeRingCenters( zeroStagePoints, rings );
    for ( size_t ringIdx = 0; ringIdx < rings.size(); ++ringIdx )
        if ( !present[ringIdx] )
            followNeighbours( ringIdx, rings, zeroStagePoints, ringCenters, present, motions );
    return motions;
}

std::vector<MR::EdgePath> findCrownEdgePaths( const MR::MeshTopology& topology, const MR::FaceBitSet& crownFaces )
{
    return MR::findLeftBoundaryInsideMesh( topology, crownFaces & topology.getValidFaces() );
}

RingLabels labelRingVerts( const MR::MeshTopology& topology, const DentalContainer<MR::VertBitSet>& marginVerts )
{
    RingLabels labels;
    labels.toothOfVert.resize( topology.vertSize(), cNoTooth );
    for ( const auto ring : marginVerts )
    {
        const int toothIndex = int( labels.teeth.size() );
        labels.teeth.push_back( ring.id() );
        for ( const MR::VertId v : *ring )
        {
            if ( v >= labels.toothOfVert.size() )
                continue;
            int& label = labels.toothOfVert[v];
            label = label == cNoTooth ? toothIndex : cSeveralTeeth;
        }
    }
    return labels;
}

} // namespace RealGingiva
