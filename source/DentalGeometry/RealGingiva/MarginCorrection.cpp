#include "MarginCorrection.h"

#include "BlackTriangleSaddle.h"
#include "RootClearance.h"

#include "Geometry/DisplacementSmoother.h"
#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRPointsProject.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSurfaceDistance.h"

namespace
{

// a stretch of a hole's rim on the ring of one tooth, in rim order; closed when the whole rim is that ring
struct RingRun
{
    int toothIndex = RealGingiva::cNoTooth;
    std::vector<MR::VertId> verts;
    bool closed = false;
};

std::vector<RingRun> splitRimIntoRuns( const std::vector<MR::VertId>& rimVerts, const RealGingiva::RingLabels& labels )
{
    const size_t rimSize = rimVerts.size();
    std::vector<int> rimTeeth( rimSize );
    for ( size_t i = 0; i < rimSize; ++i )
        rimTeeth[i] = labels.toothOf( rimVerts[i] );
    std::vector<RingRun> runs;
    if ( std::ranges::count( rimTeeth, rimTeeth.front() ) == std::ptrdiff_t( rimSize ) )
    {
        if ( rimTeeth.front() >= 0 )
            runs.push_back( { rimTeeth.front(), rimVerts, true } );
        return runs;
    }
    // a run starts where the tooth changes, so walking starts at such a place and wraps once
    size_t start = 0;
    while ( rimTeeth[start] == rimTeeth[( start + rimSize - 1 ) % rimSize] )
        ++start;
    for ( size_t step = 0; step < rimSize; ++step )
    {
        const size_t i = ( start + step ) % rimSize;
        if ( step == 0 || rimTeeth[i] != rimTeeth[( i + rimSize - 1 ) % rimSize] )
            runs.push_back( { rimTeeth[i], {}, false } );
        runs.back().verts.push_back( rimVerts[i] );
    }
    std::erase_if( runs, []( const RingRun& run ) { return run.toothIndex < 0 || run.verts.size() < 3; } );
    return runs;
}

std::vector<std::vector<MR::VertId>> collectHoleRims( const MR::MeshTopology& topology )
{
    std::vector<std::vector<MR::VertId>> rims;
    for ( const MR::EdgeLoop& hole : MR::findRightBoundary( topology ) )
    {
        std::vector<MR::VertId>& rim = rims.emplace_back();
        for ( const MR::EdgeId e : hole )
            rim.push_back( topology.org( e ) );
    }
    return rims;
}

std::optional<RealGingiva::PlacedTooth> placeTooth(
    const DentalContainer<const MR::Mesh*>& toothMeshes, const DentalContainer<MR::AffineXf3f>& toothXfs,
    const ToothID tooth )
{
    if ( !toothMeshes.index()[tooth] || !toothMeshes[tooth] || !toothXfs.index()[tooth] )
        return std::nullopt;
    return RealGingiva::PlacedTooth{ toothMeshes[tooth], toothXfs[tooth] };
}

// a ring lying right on its tooth makes the union with that tooth meet it along a seam it cannot cut
MR::Vector3f setIntoTooth(
    const MR::Vector3f& point, const RealGingiva::PlacedTooth& tooth, const MR::AffineXf3f& jawToTooth,
    const float depth )
{
    const MR::MeshProjectionResult projection = MR::findProjection( jawToTooth( point ), *tooth.mesh );
    const MR::Vector3f inward = -tooth.mesh->pseudonormal( projection.mtp( tooth.mesh->topology ) ) * depth;
    return tooth.xf( projection.proj.point + inward );
}

struct RingPoints
{
    MR::PointCloud cloud; // every ring vertex the scan still has
    std::vector<int> toothIndexOfPoint; // its label in RingLabels, by the point of the cloud
};

RingPoints collectRingPoints( const MR::Mesh& mesh, const RealGingiva::RingLabels& labels )
{
    RingPoints ringPoints;
    for ( MR::VertId v( 0 ); v < labels.toothOfVert.size(); ++v )
    {
        const int toothIndex = labels.toothOf( v );
        if ( toothIndex == RealGingiva::cNoTooth || !mesh.topology.hasVert( v ) )
            continue;
        ringPoints.cloud.addPoint( mesh.points[v] );
        ringPoints.toothIndexOfPoint.push_back( toothIndex );
    }
    return ringPoints;
}

// where two crowns meet, moving either ring squeezes the papilla between them into the patch beside it
std::vector<float> fadeNearNeighbours(
    const MR::Mesh& mesh, const RingRun& run, const RingPoints& ringPoints, const float fadeDistance )
{
    std::vector<float> fades( run.verts.size(), 1.f );
    if ( fadeDistance <= 0.f || ringPoints.cloud.points.empty() )
        return fades;
    const float fadeDistanceSq = fadeDistance * fadeDistance;
    const MR::VertPredicate isOwnRingPoint = [&ringPoints, &run]( const MR::VertId pointId )
    {
        return ringPoints.toothIndexOfPoint[pointId] == run.toothIndex;
    };
    for ( size_t i = 0; i < run.verts.size(); ++i )
    {
        const MR::PointsProjectionResult nearest = MR::findProjectionOnPoints(
            mesh.points[run.verts[i]], ringPoints.cloud, fadeDistanceSq, nullptr, 0.f, isOwnRingPoint );
        const float nearestSq = nearest.vId ? std::min( nearest.distSq, fadeDistanceSq ) : fadeDistanceSq;
        fades[i] = std::sqrt( nearestSq ) / fadeDistance;
    }
    return fades;
}

void correctRun(
    const MR::Mesh& mesh, const RingRun& run, const RealGingiva::PlacedTooth& tooth,
    const DataModel::MarginCorrectionParams& params, const RingPoints& ringPoints, MR::VertCoords& correctedPoints,
    RealGingiva::MarginCorrection& correction )
{
    MR::Contour3f runPoints( run.verts.size() );
    for ( size_t i = 0; i < run.verts.size(); ++i )
        runPoints[i] = mesh.points[run.verts[i]];
    GeometryUtils::smoothContourTaubin( runPoints, params.smoothIterations, run.closed );
    const std::vector<float> fades = fadeNearNeighbours( mesh, run, ringPoints, params.neighbourFade );
    const float maxShift = std::max( params.maxShift, 0.f );
    const MR::AffineXf3f jawToTooth = tooth.xf.inverse();
    for ( size_t i = 0; i < run.verts.size(); ++i )
    {
        const MR::VertId v = run.verts[i];
        MR::Vector3f shift = setIntoTooth( runPoints[i], tooth, jawToTooth, params.toothClearance ) - mesh.points[v];
        if ( const float shiftLength = shift.length(); shiftLength > maxShift )
            shift *= maxShift / shiftLength;
        shift *= fades[i];
        correctedPoints[v] = mesh.points[v] + shift;
        correction.maxRingShift = std::max( correction.maxRingShift, shift.length() );
        correction.movedRingVertCount += size_t( shift.lengthSq() > 0.f );
    }
}

MR::VertBitSet findBlendBand( const MR::Mesh& mesh, const MR::VertBitSet& ringVerts, const float blendRadius )
{
    const MR::VertScalars distances = MR::computeSurfaceDistances( mesh, ringVerts, blendRadius );
    MR::VertBitSet bandVerts( mesh.topology.vertSize() );
    for ( const MR::VertId v : mesh.topology.getValidVerts() )
        if ( distances[v] < blendRadius )
            bandVerts.set( v );
    return bandVerts - ringVerts - mesh.topology.findBdVerts();
}

} // namespace

namespace RealGingiva
{

MarginCorrection correctMargins(
    MR::Mesh& mesh, const RingLabels& ringLabels, const DentalContainer<const MR::Mesh*>& toothMeshes,
    const DentalContainer<MR::AffineXf3f>& toothXfs, const DataModel::MarginCorrectionParams& params )
{
    MarginCorrection correction;
    if ( !params.enabled || params.smoothIterations <= 0 )
        return correction;
    MR::VertCoords correctedPoints = mesh.points;
    MR::VertBitSet ringVerts( mesh.topology.vertSize() );
    const RingPoints ringPoints = params.neighbourFade > 0.f ? collectRingPoints( mesh, ringLabels ) : RingPoints{};
    for ( const std::vector<MR::VertId>& rim : collectHoleRims( mesh.topology ) )
        for ( const RingRun& run : splitRimIntoRuns( rim, ringLabels ) )
            if ( const auto tooth = placeTooth( toothMeshes, toothXfs, ringLabels.teeth[run.toothIndex] ) )
            {
                correctRun( mesh, run, *tooth, params, ringPoints, correctedPoints, correction );
                for ( const MR::VertId v : run.verts )
                    ringVerts.set( v );
            }
    if ( correction.movedRingVertCount == 0 )
        return correction;

    const MR::VertBitSet bandVerts = findBlendBand( mesh, ringVerts, params.blendRadius );
    if ( bandVerts.any() )
        GeometryUtils::DisplacementSmoother( mesh.topology, bandVerts ).apply( mesh.points, correctedPoints );
    correction.blendedVertCount = bandVerts.count();
    mesh.points = std::move( correctedPoints );
    mesh.invalidateCaches();
    if ( bandVerts.none() )
        return correction;

    const RootClearanceStats clearance = keepClearOfStillTeeth(
        mesh, bandVerts, toothMeshes, toothXfs, {},
        { .minClearance = params.toothClearance, .iterations = 1, .keepZeroStageShortfall = false } );
    correction.pushedOutVertCount = size_t( clearance.intrudedVertCount );
    return correction;
}

} // namespace RealGingiva
