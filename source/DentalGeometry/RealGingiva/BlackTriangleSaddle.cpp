#include "BlackTriangleSaddle.h"

#include "MRMesh/MRMeshIntersect.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRParallelFor.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace
{

// a step that leaves the balance worse is halved and costs an evaluation too
constexpr int cBalanceEvaluations = 8;
// the depth a saddle point needs is found to this precision
constexpr float cDepthStep = 0.05f;
// near the papilla tips the gingiva touches the teeth, so only the middle of the saddle decides how deep it hangs
constexpr float cMinProfileForSag = 0.25f;

struct ToothDistance
{
    float distance = FLT_MAX;
    MR::Vector3f closestPoint;
};

// The teeth around a saddle and how far from them its points are looked for.
struct SaddleTeeth
{
    const RealGingiva::PlacedTooth& first;
    const RealGingiva::PlacedTooth& second;
    MR::AffineXf3f firstInverseXf;
    MR::AffineXf3f secondInverseXf;
    MR::Vector3f occlusalDir;
    // no saddle point is further from a tooth than this; the search for a closer one stops there
    float distanceLimitSq = FLT_MAX;
};

ToothDistance distanceToTooth(
    const RealGingiva::PlacedTooth& tooth, const MR::AffineXf3f& inverseXf, const MR::Vector3f& point,
    const float distanceLimitSq )
{
    ToothDistance toothDistance;
    if ( !tooth.mesh )
        return toothDistance;
    const auto signedDistance = MR::findSignedDistance( inverseXf( point ), *tooth.mesh, distanceLimitSq );
    if ( !signedDistance )
        return toothDistance;
    toothDistance.distance = signedDistance->dist;
    toothDistance.closestPoint = tooth.xf( signedDistance->proj.point );
    return toothDistance;
}

struct SaddlePoint
{
    MR::Vector3f point;
    float clearance = FLT_MAX;
};

// The distances to both teeth at a point; the imbalance is FLT_MAX for a point out of reach of either.
struct PointBalance
{
    ToothDistance first;
    ToothDistance second;
    float imbalance = FLT_MAX;
};

PointBalance measureBalance( const MR::Vector3f& point, const SaddleTeeth& teeth )
{
    PointBalance balance{
        .first = distanceToTooth( teeth.first, teeth.firstInverseXf, point, teeth.distanceLimitSq ),
        .second = distanceToTooth( teeth.second, teeth.secondInverseXf, point, teeth.distanceLimitSq ) };
    if ( balance.first.distance != FLT_MAX && balance.second.distance != FLT_MAX )
        balance.imbalance = std::abs( balance.second.distance - balance.first.distance );
    return balance;
}

// Across the occlusal direction, as far as the two distances differ; none when the point is out of reach.
MR::Vector3f findBalancingStep( const PointBalance& balance, const MR::Vector3f& occlusalDir )
{
    MR::Vector3f firstToSecond = balance.second.closestPoint - balance.first.closestPoint;
    firstToSecond -= occlusalDir * MR::dot( firstToSecond, occlusalDir );
    if ( balance.imbalance == FLT_MAX || firstToSecond.lengthSq() <= 0.f )
        return {};
    return ( balance.second.distance - balance.first.distance ) * firstToSecond.normalized();
}

// Slides the point across the occlusal direction to where it is equally far from both teeth.
SaddlePoint placeBetweenTeeth( const MR::Vector3f& start, const SaddleTeeth& teeth )
{
    MR::Vector3f point = start;
    PointBalance balance = measureBalance( point, teeth );
    MR::Vector3f fullStep = findBalancingStep( balance, teeth.occlusalDir );
    float stepScale = 0.5f;
    // where the teeth meet, a full step swings the point from inside one tooth deep into the other
    for ( int evaluation = 0; evaluation < cBalanceEvaluations && fullStep != MR::Vector3f(); ++evaluation )
    {
        const MR::Vector3f candidate = point + fullStep * stepScale;
        const PointBalance candidateBalance = measureBalance( candidate, teeth );
        if ( candidateBalance.imbalance >= balance.imbalance )
        {
            stepScale *= 0.5f;
            continue;
        }
        point = candidate;
        balance = candidateBalance;
        fullStep = findBalancingStep( balance, teeth.occlusalDir );
        stepScale = 0.5f;
    }
    return { point, std::min( balance.first.distance, balance.second.distance ) };
}

float parabola( const float t )
{
    return 4.f * t * ( 1.f - t );
}

bool clearsTeeth( const MR::Vector3f& base, const float depth, const SaddleTeeth& teeth, const float requiredClearance )
{
    return placeBetweenTeeth( base - teeth.occlusalDir * depth, teeth ).clearance >= requiredClearance;
}

// Bisected rather than stepped: the gap between two teeth only widens away from their contact.
float depthToClear(
    const MR::Vector3f& base, const SaddleTeeth& teeth, const float requiredClearance, const float maxDepth )
{
    if ( clearsTeeth( base, 0.f, teeth, requiredClearance ) )
        return 0.f;
    if ( !clearsTeeth( base, maxDepth, teeth, requiredClearance ) )
        return maxDepth;
    float shallowDepth = 0.f;
    float deepDepth = maxDepth;
    while ( deepDepth - shallowDepth > cDepthStep )
    {
        const float middleDepth = 0.5f * ( shallowDepth + deepDepth );
        ( clearsTeeth( base, middleDepth, teeth, requiredClearance ) ? deepDepth : shallowDepth ) = middleDepth;
    }
    return deepDepth;
}

// The straight line between the tips, `stepCount` steps long, and how far from it the saddle hangs at each point.
struct SaddleSpan
{
    MR::Vector3f from;
    MR::Vector3f to;
    int stepCount = 2;

    MR::Vector3f pointAt( const size_t innerIndex ) const
    {
        return MR::lerp( from, to, float( innerIndex + 1 ) / float( stepCount ) );
    }
    float profileAt( const size_t innerIndex ) const
    {
        return parabola( float( innerIndex + 1 ) / float( stepCount ) );
    }
};

// The sag each inner point asks for to keep clear of both teeth; the saddle hangs by the deepest of them.
float computeSaddleSag( const SaddleSpan& span, const SaddleTeeth& teeth, const RealGingiva::SaddleParams& params )
{
    const float minSag = std::min( params.minSag, params.maxSag );
    std::vector<float> requiredSags( span.stepCount - 1, minSag );
    MR::ParallelFor(
        requiredSags,
        [&]( const size_t i )
        {
            const float profile = span.profileAt( i );
            if ( profile < cMinProfileForSag )
                return;
            const float depth =
                depthToClear( span.pointAt( i ), teeth, params.crownClearance * profile, params.maxSag * profile );
            requiredSags[i] = depth / profile;
        } );
    return std::min( std::max( minSag, *std::ranges::max_element( requiredSags ) ), params.maxSag );
}

// The points hung `sag` below the line by the parabola and slid midway between the teeth, and the clearance they keep.
void hangSaddlePoints( const SaddleSpan& span, const SaddleTeeth& teeth, RealGingiva::Saddle& saddle )
{
    saddle.points.resize( span.stepCount - 1 );
    std::vector<float> clearances( span.stepCount - 1, FLT_MAX );
    MR::ParallelFor(
        saddle.points,
        [&]( const size_t i )
        {
            const float profile = span.profileAt( i );
            const MR::Vector3f hung = span.pointAt( i ) - teeth.occlusalDir * ( saddle.sag * profile );
            const SaddlePoint saddlePoint = placeBetweenTeeth( hung, teeth );
            // the tips are where the scan has them, so the slide to the middle fades out towards them
            saddle.points[i] = MR::lerp( hung, saddlePoint.point, std::min( 1.f, profile / cMinProfileForSag ) );
            if ( profile >= cMinProfileForSag )
                clearances[i] = saddlePoint.clearance;
        } );
    saddle.clearance = *std::ranges::min_element( clearances );
    if ( saddle.clearance == FLT_MAX )
        saddle.clearance = 0.f;
}

bool isFaceAroundVert( const MR::MeshTopology& topology, const MR::FaceId f, const MR::VertId v )
{
    const MR::ThreeVertIds triVerts = topology.getTriVerts( f );
    return v && std::ranges::find( triVerts, v ) != triVerts.end();
}

// A segment leaving a vertex meets the faces around it only there, so they are skipped for that segment alone.
bool segmentPassesThroughMesh(
    const MR::Mesh& mesh, const MR::Vector3f& start, const MR::Vector3f& end, const MR::VertId startVert,
    const MR::VertId endVert )
{
    const MR::Line3f segment( start, end - start );
    const auto awayFromSegmentEnds = [&]( const MR::FaceId f )
    {
        return !isFaceAroundVert( mesh.topology, f, startVert ) && !isFaceAroundVert( mesh.topology, f, endVert );
    };
    return bool( MR::rayMeshIntersect( mesh, segment, 0.f, 1.f, nullptr, false, awayFromSegmentEnds ) );
}

} // namespace

namespace RealGingiva
{

Saddle layOutSaddle(
    const MR::Vector3f& from, const MR::Vector3f& to, const PlacedTooth& firstTooth, const PlacedTooth& secondTooth,
    const MR::Vector3f& occlusalDir, const SaddleParams& params, const float spacing )
{
    const float tipDistance = ( to - from ).length();
    const SaddleSpan span{
        .from = from,
        .to = to,
        .stepCount = std::max( 2, int( std::ceil( tipDistance / std::max( spacing, 0.05f ) ) ) ) };
    // a saddle point is between the tips and at most maxSag below them, and the tips touch the teeth
    const float distanceLimit = tipDistance + params.maxSag + params.crownClearance;
    const SaddleTeeth teeth{
        .first = firstTooth,
        .second = secondTooth,
        .firstInverseXf = firstTooth.xf.inverse(),
        .secondInverseXf = secondTooth.xf.inverse(),
        .occlusalDir = occlusalDir,
        .distanceLimitSq = distanceLimit * distanceLimit };

    Saddle saddle;
    saddle.sag = computeSaddleSag( span, teeth, params );
    hangSaddlePoints( span, teeth, saddle );
    return saddle;
}

bool bridgePassesThroughScan(
    const MR::Mesh& mesh, const MR::VertId from, const MR::VertId to, const std::vector<MR::Vector3f>& points )
{
    std::vector<MR::Vector3f> path;
    path.reserve( points.size() + 2 );
    path.push_back( mesh.points[from] );
    path.insert( path.end(), points.begin(), points.end() );
    path.push_back( mesh.points[to] );
    const size_t lastSegment = path.size() - 2;
    bool passes = false;
    for ( size_t i = 0; i <= lastSegment && !passes; ++i )
    {
        const MR::VertId startVert = i == 0 ? from : MR::VertId();
        const MR::VertId endVert = i == lastSegment ? to : MR::VertId();
        passes = segmentPassesThroughMesh( mesh, path[i], path[i + 1], startVert, endVert );
    }
    return passes;
}

} // namespace RealGingiva
