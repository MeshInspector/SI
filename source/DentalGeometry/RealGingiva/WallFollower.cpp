#include "WallFollower.h"

#include "BaseRing.h"
#include "CrownPatches.h"

#include "MRMesh/MRMeshMath.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRPolyline2Collide.h"
#include "MRMesh/MRPolylineProject.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSurfaceDistance.h"
#include "MRMesh/MRVector2.h"

#include <optional>

namespace
{

// mm further than the nearest ring at which a ring's pull falls e times: a base vertex goes with the crown above it
constexpr float cOwnershipFalloff = 1.5f;

void fillRingWeights(
    const float* const ringDistances, const std::vector<bool>& missingRings, float* const ringWeights,
    const size_t ringCount )
{
    // measured from the nearest ring, not from the vertex: the wall below puts every crown several mm away
    float nearestDistance = FLT_MAX;
    for ( size_t ringIdx = 0; ringIdx < ringCount; ++ringIdx )
        if ( !missingRings[ringIdx] )
            nearestDistance = std::min( nearestDistance, ringDistances[ringIdx] );
    float totalWeight = 0.f;
    for ( size_t ringIdx = 0; ringIdx < ringCount; ++ringIdx )
    {
        // a ring the surface never reaches is left at FLT_MAX and weighs nothing
        ringWeights[ringIdx] = ringDistances[ringIdx] < FLT_MAX && !missingRings[ringIdx]
            ? std::exp( -( ringDistances[ringIdx] - nearestDistance ) / cOwnershipFalloff )
            : 0.f;
        totalWeight += ringWeights[ringIdx];
    }
    // a vertex only missing teeth reach is carried by them after all, by their blend of the neighbours
    if ( totalWeight > 0.f )
        for ( size_t ringIdx = 0; ringIdx < ringCount; ++ringIdx )
            ringWeights[ringIdx] /= totalWeight;
    else if ( std::ranges::any_of( missingRings, std::identity{} ) )
        fillRingWeights( ringDistances, std::vector<bool>( ringCount, false ), ringWeights, ringCount );
}

MR::Vector3f flattenOntoBase(
    const MR::Vector3f& point, const MR::Vector3f& occlusalDir, const float bottomOcclusalLevel )
{
    return point - occlusalDir * ( MR::dot( occlusalDir, point ) - bottomOcclusalLevel );
}

// the base is what the model is printed on: it follows the teeth across its plane, never off it
MR::Vector3f moveAcrossTheBase(
    const MR::Vector3f& zeroStagePoint, const float* const ringWeights,
    const std::vector<RealGingiva::RingMotion>& motions, const MR::Vector3f& occlusalDir,
    const float bottomOcclusalLevel )
{
    // a tooth left where it was contributes no shift, which is what holds the base under it still
    MR::Vector3f movedPoint = zeroStagePoint;
    for ( size_t ringIdx = 0; ringIdx < motions.size(); ++ringIdx )
        if ( motions[ringIdx].moves && ringWeights[ringIdx] > 0.f )
            movedPoint += ringWeights[ringIdx] * ( motions[ringIdx].apply( zeroStagePoint ) - zeroStagePoint );
    return flattenOntoBase( movedPoint, occlusalDir, bottomOcclusalLevel );
}

constexpr int cMaxLoopStraightenings = 16;

struct LoopCrossing
{
    size_t firstEdge = 0; // the edge from loop position firstEdge to the next crosses the one from lastEdge to the next
    size_t lastEdge = 0;
};

// the loop position a segment of the closed polyline starts at
size_t segmentStart( const MR::Polyline2& loopLine, const MR::UndirectedEdgeId segment, const size_t loopSize )
{
    const size_t org = size_t( loopLine.topology.org( segment ) );
    const size_t dest = size_t( loopLine.topology.dest( segment ) );
    return ( org + 1 ) % loopSize == dest ? org : dest;
}

std::optional<LoopCrossing> findShortestLoopCrossing( const std::vector<MR::Vector2f>& loopPoints )
{
    const size_t loopSize = loopPoints.size();
    MR::Polyline2 loopLine;
    loopLine.addFromPoints( loopPoints.data(), loopSize, true );
    std::optional<LoopCrossing> shortest;
    size_t shortestSide = loopSize;
    for ( const MR::UndirectedEdgeUndirectedEdge& crossing : MR::findSelfCollidingEdges( loopLine ) )
    {
        const size_t first = segmentStart( loopLine, crossing.aUndirEdge, loopSize );
        const size_t second = segmentStart( loopLine, crossing.bUndirEdge, loopSize );
        const size_t i = std::min( first, second );
        const size_t j = std::max( first, second );
        const size_t side = std::min( j - i, loopSize - ( j - i ) );
        if ( side < shortestSide )
        {
            shortestSide = side;
            shortest = LoopCrossing{ i, j };
        }
    }
    return shortest;
}

void layOnChord( const std::vector<MR::VertId>& loopVerts, const size_t from, const size_t to, MR::VertCoords& points )
{
    const size_t loopSize = loopVerts.size();
    const size_t span = ( to + loopSize - from ) % loopSize;
    const MR::Vector3f start = points[loopVerts[from]];
    const MR::Vector3f end = points[loopVerts[to]];
    for ( size_t step = 1; step < span; ++step )
        points[loopVerts[( from + step ) % loopSize]] = start + ( end - start ) * ( float( step ) / float( span ) );
}

// the teeth can twist the base ring into a loop crossing itself in its plane
void straightenLoopCrossings(
    const std::vector<MR::VertId>& loopVerts, const MR::Vector3f& occlusalDir, MR::VertCoords& points )
{
    const size_t loopSize = loopVerts.size();
    if ( loopSize < 4 )
        return;
    const auto [axisU, axisV] = occlusalDir.perpendicular();
    std::vector<MR::Vector2f> loopPoints( loopSize );
    for ( int straightening = 0; straightening < cMaxLoopStraightenings; ++straightening )
    {
        for ( size_t k = 0; k < loopSize; ++k )
            loopPoints[k] = { MR::dot( points[loopVerts[k]], axisU ), MR::dot( points[loopVerts[k]], axisV ) };
        const auto crossing = findShortestLoopCrossing( loopPoints );
        if ( !crossing )
            return;
        const size_t innerSide = crossing->lastEdge - crossing->firstEdge;
        if ( innerSide <= loopSize - innerSide )
            layOnChord( loopVerts, crossing->firstEdge, ( crossing->lastEdge + 1 ) % loopSize, points );
        else
            layOnChord( loopVerts, crossing->lastEdge, ( crossing->firstEdge + 1 ) % loopSize, points );
    }
}

// each loop of the base ring, the bottom's edge, as indices into baseRingVerts in the order the loop runs
std::vector<std::vector<size_t>> orderBaseLoops(
    const MR::MeshTopology& topology, const MR::FaceBitSet& bottom, const std::vector<MR::VertId>& baseRingVerts )
{
    MR::HashMap<MR::VertId, size_t> baseRingIdxOfVert;
    for ( size_t baseRingIdx = 0; baseRingIdx < baseRingVerts.size(); ++baseRingIdx )
        baseRingIdxOfVert[baseRingVerts[baseRingIdx]] = baseRingIdx;
    std::vector<std::vector<size_t>> loops;
    for ( const MR::EdgeLoop& edgeLoop : MR::findLeftBoundary( topology, bottom ) )
    {
        std::vector<size_t>& loop = loops.emplace_back();
        for ( const MR::EdgeId e : edgeLoop )
            if ( const auto found = baseRingIdxOfVert.find( topology.org( e ) ); found != baseRingIdxOfVert.end() )
                loop.push_back( found->second );
    }
    return loops;
}

// The arc along a base loop, the loop's positions in the order it runs.
struct LoopArcs
{
    std::vector<float> arcLengths; // from the loop's first position to each, the loop's whole length last

    float forwardArc( const size_t from, const size_t to ) const
    {
        const float arc = arcLengths[to] - arcLengths[from];
        return arc >= 0.f ? arc : arc + arcLengths.back();
    }
};

// The gaussian over the arc along the loop; it is cut off past 1.5 radius, where it weighs about a percent.
struct ArcKernel
{
    float sigma = 0.f;
    float reach = 0.f;

    float weigh( const float forwardArc, const float loopLength ) const
    {
        const float arcDistance = std::min( forwardArc, loopLength - forwardArc ) / sigma;
        return std::exp( -0.5f * arcDistance * arcDistance );
    }
};

void addWeighted( const float kernel, const float* const values, const size_t valueCount, float* const blended )
{
    for ( size_t valueIdx = 0; valueIdx < valueCount; ++valueIdx )
        blended[valueIdx] += kernel * values[valueIdx];
}

// the values of the base vertex at loop position k blended with its neighbours', walking out both ways to the reach
void blendAround(
    const size_t k, const std::vector<size_t>& loop, const LoopArcs& arcs, const ArcKernel& kernel,
    const size_t valueCount, const std::vector<float>& values, float* const blended )
{
    const size_t loopSize = loop.size();
    const float loopLength = arcs.arcLengths.back();
    float kernelSum = 0.f;
    size_t forwardCount = 0;
    for ( ; forwardCount < loopSize; ++forwardCount )
    {
        const size_t neighbour = ( k + forwardCount ) % loopSize;
        const float forwardArc = arcs.forwardArc( k, neighbour );
        if ( forwardArc > kernel.reach )
            break;
        const float weight = kernel.weigh( forwardArc, loopLength );
        kernelSum += weight;
        addWeighted( weight, values.data() + loop[neighbour] * valueCount, valueCount, blended );
    }
    // a short loop is walked round once: the backward walk stops where the forward one ended
    for ( size_t backStep = 1; forwardCount + backStep <= loopSize; ++backStep )
    {
        const size_t neighbour = ( k + loopSize - backStep ) % loopSize;
        const float backwardArc = arcs.forwardArc( neighbour, k );
        if ( backwardArc > kernel.reach )
            break;
        const float weight = kernel.weigh( backwardArc, loopLength );
        kernelSum += weight;
        addWeighted( weight, values.data() + loop[neighbour] * valueCount, valueCount, blended );
    }
    for ( size_t valueIdx = 0; valueIdx < valueCount; ++valueIdx )
        blended[valueIdx] /= kernelSum;
}

// valueCount values per base vertex, each blended with its neighbours' along the loop by a gaussian of the arc between
void smoothAlongLoop(
    const std::vector<size_t>& loop, const MR::VertCoords& points, const std::vector<MR::VertId>& baseRingVerts,
    const size_t valueCount, const float radius, std::vector<float>& values )
{
    const size_t loopSize = loop.size();
    LoopArcs arcs{ std::vector<float>( loopSize + 1, 0.f ) };
    for ( size_t k = 0; k < loopSize; ++k )
        arcs.arcLengths[k + 1] = arcs.arcLengths[k] +
            ( points[baseRingVerts[loop[( k + 1 ) % loopSize]]] - points[baseRingVerts[loop[k]]] ).length();
    const ArcKernel kernel{ .sigma = 0.5f * radius, .reach = 1.5f * radius };
    std::vector<float> smoothedValues( loopSize * valueCount, 0.f );
    MR::ParallelFor(
        size_t( 0 ), loopSize, [&]( const size_t k )
        { blendAround( k, loop, arcs, kernel, valueCount, values, smoothedValues.data() + k * valueCount ); } );
    for ( size_t k = 0; k < loopSize; ++k )
        std::copy_n( smoothedValues.data() + k * valueCount, valueCount, values.data() + loop[k] * valueCount );
}

// a base vertex of the zero stage lies on its ring up to the rounding of the collapses that coarsened it
constexpr float cMaxOffBaseRing = 0.05f;

// ringPolyline holds the ring's points as its vertices, slice by slice
RealGingiva::BaseRingPlace findBaseRingPlace(
    const MR::Polyline3& ringPolyline, const MR::Vector3f& point, float& distanceOffRing )
{
    const MR::PolylineProjectionResult3 projection = MR::findProjectionOnPolyline( point, ringPolyline );
    distanceOffRing = std::sqrt( projection.distSq );
    const MR::EdgeId edge = projection.line;
    const int sliceCount = int( ringPolyline.points.size() );
    MR::VertId slice = ringPolyline.topology.org( edge );
    if ( ringPolyline.topology.dest( edge ) != MR::VertId( ( slice + 1 ) % sliceCount ) )
        slice = ringPolyline.topology.dest( edge );
    const MR::Vector3f& start = ringPolyline.points[slice];
    const MR::Vector3f segment = ringPolyline.points[MR::VertId( ( slice + 1 ) % sliceCount )] - start;
    const float share = segment.lengthSq() > 0.f
        ? std::clamp( MR::dot( projection.point - start, segment ) / segment.lengthSq(), 0.f, 1.f )
        : 0.f;
    return { size_t( slice ), share };
}

// how many faces of the bottom turned over against the zero stage: the base ring folded across itself
size_t countTurnedFaces(
    const MR::MeshTopology& topology, const MR::VertCoords& zeroStagePoints, const MR::VertCoords& points,
    const std::vector<MR::FaceId>& faces )
{
    size_t turnedCount = 0;
    for ( const MR::FaceId f : faces )
        if ( RealGingiva::isFaceTurned(
                 MR::dirDblArea( topology, zeroStagePoints, f ), MR::dirDblArea( topology, points, f ) ) )
            ++turnedCount;
    return turnedCount;
}

} // namespace

namespace RealGingiva
{

MR::Expected<void> WallFollower::prepare(
    const MR::Mesh& zeroStageMesh, const std::shared_ptr<const MR::MeshTopology>& zeroStageTopology,
    const DataModel::RealGingivaMarkup& markup, const std::vector<MarginRing>& rings, const float baseSmoothingRadius,
    const DataModel::BaseRingLayout* baseRing )
{
    baseRingVerts_.clear();
    baseRing_.reset();
    baseRingPlaces_.clear();
    baseLoops_.clear();
    bottomSmoother_.reset();
    bottomFaces_.clear();
    ringCount_ = rings.size();
    ringVerts_.clear();
    {
        std::scoped_lock lock( ringDistancesMutex_ );
        ringDistances_.reset();
    }
    ringWeights_.clear();
    stageRingFailureLogged_ = false;
    wallSmoother_.reset();

    const MR::MeshTopology& topology = zeroStageMesh.topology;
    if ( markup.exportRegions.wall.none() || markup.exportRegions.bottom.none() )
        return {};
    if ( rings.empty() )
        return MR::unexpected( "No margin rings to carry the wall by" );

    const MR::VertBitSet wallVerts = MR::getIncidentVerts( topology, markup.exportRegions.wall );
    const MR::VertBitSet bottomVerts = MR::getIncidentVerts( topology, markup.exportRegions.bottom );
    const MR::VertBitSet baseVerts = bottomVerts & wallVerts;
    const MR::VertBitSet trimlineVerts = wallVerts & MR::getIncidentVerts( topology, markup.deformable );
    baseRingVerts_.reserve( baseVerts.count() );
    for ( const MR::VertId v : baseVerts )
        baseRingVerts_.push_back( v );
    if ( baseRingVerts_.empty() )
        return {};

    baseLoops_ = orderBaseLoops( topology, markup.exportRegions.bottom, baseRingVerts_ );
    ringVerts_.reserve( ringCount_ );
    for ( const MarginRing& ring : rings )
        ringVerts_.push_back( ring.verts );
    baseSmoothingRadius_ = baseSmoothingRadius;
    // here rather than on the stages, which would all work them out at once in parallel
    if ( !baseRing || !placeOnBaseRing_( zeroStageMesh.points, *baseRing ) )
        findRingWeights_( zeroStageMesh, std::vector<bool>( ringCount_, false ) );
    for ( const MR::FaceId f : markup.exportRegions.bottom )
        bottomFaces_.push_back( f );
    if ( const MR::VertBitSet bottomInnerVerts = bottomVerts - baseVerts; bottomInnerVerts.any() )
        bottomSmoother_ = std::make_unique<GeometryUtils::DisplacementSmoother>( zeroStageTopology, bottomInnerVerts );

    const MR::VertBitSet wallInteriorVerts = wallVerts - baseVerts - trimlineVerts;
    if ( wallInteriorVerts.any() )
        wallSmoother_ = std::make_unique<GeometryUtils::DisplacementSmoother>( zeroStageTopology, wallInteriorVerts );
    return {};
}

std::vector<float> WallFollower::computeRingDistances_( const MR::Mesh& zeroStageMesh ) const
{
    MR::VertBitSet baseVerts( zeroStageMesh.topology.vertSize() );
    for ( const MR::VertId v : baseRingVerts_ )
        baseVerts.set( v );
    // distance runs over the wall as well, so a base vertex is carried by the crowns standing above it
    std::vector<float> ringDistances( ringCount_ * baseRingVerts_.size(), FLT_MAX );
    MR::ParallelFor(
        size_t( 0 ), ringCount_,
        [&]( const size_t ringIdx )
        {
            MR::VertBitSet ringSources( zeroStageMesh.topology.vertSize() );
            for ( const MR::VertId v : ringVerts_[ringIdx] )
                ringSources.set( v );
            const MR::VertScalars distances = MR::computeSurfaceDistances( zeroStageMesh, ringSources, baseVerts );
            for ( size_t baseRingIdx = 0; baseRingIdx < baseRingVerts_.size(); ++baseRingIdx )
                ringDistances[baseRingIdx * ringCount_ + ringIdx] = distances[baseRingVerts_[baseRingIdx]];
        } );
    return ringDistances;
}

std::shared_ptr<const std::vector<float>> WallFollower::findRingDistances_( const MR::Mesh& zeroStageMesh ) const
{
    {
        std::scoped_lock lock( ringDistancesMutex_ );
        if ( ringDistances_ )
            return ringDistances_;
    }
    // computed unlocked: its parallel loops may run another stage's deform on this thread, which takes the lock too
    auto ringDistances = std::make_shared<const std::vector<float>>( computeRingDistances_( zeroStageMesh ) );
    std::scoped_lock lock( ringDistancesMutex_ );
    if ( !ringDistances_ )
        ringDistances_ = std::move( ringDistances );
    return ringDistances_;
}

bool WallFollower::placeOnBaseRing_( const MR::VertCoords& zeroStagePoints, const DataModel::BaseRingLayout& baseRing )
{
    if ( !baseRing.isConsistent() )
    {
        Logs::warn( "Real gingiva: the base ring layout is inconsistent, so the base is carried by the teeth" );
        return false;
    }
    MR::Polyline3 ringPolyline;
    ringPolyline.addFromPoints( baseRing.zeroStageRing.data(), baseRing.zeroStageRing.size(), true );
    std::vector<BaseRingPlace> places( baseRingVerts_.size() );
    std::vector<float> distancesOffRing( baseRingVerts_.size() );
    MR::ParallelFor(
        baseRingVerts_,
        [&]( const size_t baseRingIdx )
        {
            places[baseRingIdx] = findBaseRingPlace(
                ringPolyline, zeroStagePoints[baseRingVerts_[baseRingIdx]], distancesOffRing[baseRingIdx] );
        } );
    if ( const float farthestOffRing = *std::ranges::max_element( distancesOffRing );
         farthestOffRing > cMaxOffBaseRing )
    {
        Logs::warn(
            "Real gingiva: a vertex of the base lies {:.3f} mm off the ring its zero stage laid out, so the base is "
            "carried by the teeth instead of laid out on each stage",
            farthestOffRing );
        return false;
    }
    baseRing_ = baseRing;
    baseRingPlaces_ = std::move( places );
    return true;
}

std::vector<MR::Vector3f> WallFollower::layOutStageBaseRing( const DataModel::GingivaDeformerInput& input ) const
{
    if ( !baseRing_ )
        return {};
    return layOutBaseRing( *baseRing_, input.zeroStageToothXfs, input.targetToothXfs );
}

void WallFollower::placeBase(
    const DataModel::GingivaDeformerInput& input, const std::vector<RingMotion>& motions,
    const std::vector<MR::Vector3f>& stageBaseRing, MR::VertCoords& points ) const
{
    if ( isIdle() )
        return;
    assert( motions.size() == ringCount_ && points.size() == input.zeroStageMesh.points.size() );
    if ( baseRing_ && stageBaseRing.size() == baseRing_->zeroStageRing.size() )
    {
        layBaseOnStageRing_( input, stageBaseRing, points );
    }
    else
    {
        if ( baseRing_ )
            logStageRingFailure_( stageBaseRing.size() );
        carryBaseByRings_( input, motions, points );
    }
    untangleBaseLoops_( input.basis.occlusalDir.normalized(), points );
    // laying out the positions themselves turns faces over: the bottom is a horseshoe, not convex
    if ( bottomSmoother_ )
        bottomSmoother_->apply( input.zeroStageMesh.points, points );
}

void WallFollower::layBaseOnStageRing_(
    const DataModel::GingivaDeformerInput& input, const std::vector<MR::Vector3f>& stageBaseRing,
    MR::VertCoords& points ) const
{
    const MR::VertCoords& zeroStagePoints = input.zeroStageMesh.points;
    const std::vector<MR::Vector3f>& zeroStageRing = baseRing_->zeroStageRing;
    // a move of 3 floats per base vertex, so that it is smoothed along the loops as the weights are
    std::vector<float> moves( baseRingVerts_.size() * 3 );
    MR::ParallelFor(
        baseRingVerts_,
        [&]( const size_t baseRingIdx )
        {
            const BaseRingPlace& place = baseRingPlaces_[baseRingIdx];
            const size_t nextSlice = ( place.slice + 1 ) % zeroStageRing.size();
            const MR::Vector3f move = MR::lerp(
                stageBaseRing[place.slice] - zeroStageRing[place.slice],
                stageBaseRing[nextSlice] - zeroStageRing[nextSlice], place.share );
            std::copy_n( &move.x, 3, moves.data() + baseRingIdx * 3 );
        } );
    // the ring has corners, which a stage shifts along its slices: unsmoothed, the edges at a corner swing round it
    if ( baseSmoothingRadius_ > 0.f )
        for ( const std::vector<size_t>& loop : baseLoops_ )
            smoothAlongLoop( loop, zeroStagePoints, baseRingVerts_, 3, baseSmoothingRadius_, moves );
    const MR::Vector3f occlusalDir = input.basis.occlusalDir.normalized();
    MR::ParallelFor(
        baseRingVerts_,
        [&]( const size_t baseRingIdx )
        {
            const float* const move = moves.data() + baseRingIdx * 3;
            const MR::VertId v = baseRingVerts_[baseRingIdx];
            points[v] = flattenOntoBase(
                zeroStagePoints[v] + MR::Vector3f( move[0], move[1], move[2] ), occlusalDir,
                input.markup.bottomOcclusalLevel );
        } );
}

void WallFollower::carryBaseByRings_(
    const DataModel::GingivaDeformerInput& input, const std::vector<RingMotion>& motions, MR::VertCoords& points ) const
{
    const MR::VertCoords& zeroStagePoints = input.zeroStageMesh.points;
    const MR::Vector3f occlusalDir = input.basis.occlusalDir.normalized();
    std::vector<bool> missingRings( ringCount_, false );
    for ( size_t ringIdx = 0; ringIdx < ringCount_; ++ringIdx )
        missingRings[ringIdx] = motions[ringIdx].toothMissing;
    const std::shared_ptr<const std::vector<float>> ringWeights = findRingWeights_( input.zeroStageMesh, missingRings );
    MR::ParallelFor(
        baseRingVerts_,
        [&]( const size_t baseRingIdx )
        {
            const MR::VertId v = baseRingVerts_[baseRingIdx];
            points[v] = moveAcrossTheBase(
                zeroStagePoints[v], ringWeights->data() + baseRingIdx * ringCount_, motions, occlusalDir,
                input.markup.bottomOcclusalLevel );
        } );
}

std::vector<float> WallFollower::computeRingWeights_(
    const MR::Mesh& zeroStageMesh, const std::vector<bool>& missingRings ) const
{
    const std::shared_ptr<const std::vector<float>> ringDistances = findRingDistances_( zeroStageMesh );
    std::vector<float> ringWeights( ringDistances->size(), 0.f );
    MR::ParallelFor(
        baseRingVerts_,
        [&]( const size_t baseRingIdx )
        {
            const size_t offset = baseRingIdx * ringCount_;
            fillRingWeights( ringDistances->data() + offset, missingRings, ringWeights.data() + offset, ringCount_ );
        } );
    // surface distances jump between neighbouring base vertices, so the teeth's pull is blended along the ring
    if ( baseSmoothingRadius_ > 0.f )
        for ( const std::vector<size_t>& loop : baseLoops_ )
            smoothAlongLoop(
                loop, zeroStageMesh.points, baseRingVerts_, ringCount_, baseSmoothingRadius_, ringWeights );
    return ringWeights;
}

std::shared_ptr<const std::vector<float>> WallFollower::findRingWeights_(
    const MR::Mesh& zeroStageMesh, const std::vector<bool>& missingRings ) const
{
    return ringWeights_.findOrMake(
        missingRings, [&]
        { return std::make_shared<const std::vector<float>>( computeRingWeights_( zeroStageMesh, missingRings ) ); } );
}

void WallFollower::logStageRingFailure_( const size_t stageRingSize ) const
{
    if ( !stageRingFailureLogged_.exchange( true ) )
        Logs::warn(
            "Real gingiva: the base ring of a stage came out of {} slices against {} of the zero stage, so the base "
            "of such a stage is carried by the teeth instead",
            stageRingSize, baseRing_->zeroStageRing.size() );
}

void WallFollower::untangleBaseLoops_( const MR::Vector3f& occlusalDir, MR::VertCoords& points ) const
{
    for ( const std::vector<size_t>& loop : baseLoops_ )
    {
        std::vector<MR::VertId> loopVerts( loop.size() );
        for ( size_t k = 0; k < loop.size(); ++k )
            loopVerts[k] = baseRingVerts_[loop[k]];
        straightenLoopCrossings( loopVerts, occlusalDir, points );
    }
}

void WallFollower::follow(
    const DataModel::GingivaDeformerInput& input, const std::vector<RingMotion>& motions,
    const std::vector<MR::Vector3f>& stageBaseRing, MR::VertCoords& points ) const
{
    if ( isIdle() )
        return;
    const MR::VertCoords& zeroStagePoints = input.zeroStageMesh.points;
    placeBase( input, motions, stageBaseRing, points );

    // the displacement, not the positions, is interpolated, so a travelling ring takes the wall along unflattened
    if ( wallSmoother_ )
        wallSmoother_->apply( zeroStagePoints, points );

    if ( !input.isRealTime )
        if ( const size_t turnedCount =
                 countTurnedFaces( input.zeroStageMesh.topology, zeroStagePoints, points, bottomFaces_ ) )
            Logs::warn(
                "Real gingiva: {} of {} faces of the base turned over, the base ring folded across itself", turnedCount,
                bottomFaces_.size() );
}

} // namespace RealGingiva
