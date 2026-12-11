#include "MarginShift.h"

#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRPolylineProject.h"
#include "MRMesh/MRRegionBoundary.h"

#include <tbb/parallel_for.h>

#include <limits>

namespace
{

void addEdgePath( const MR::Mesh& mesh, const MR::EdgePath& path, MR::Polyline3& line )
{
    if ( path.empty() )
        return;
    std::vector<MR::Vector3f> pathPoints;
    pathPoints.reserve( path.size() + 1 );
    for ( const MR::EdgeId e : path )
        pathPoints.push_back( mesh.orgPnt( e ) );
    const bool closed = mesh.topology.dest( path.back() ) == mesh.topology.org( path.front() );
    if ( !closed )
        pathPoints.push_back( mesh.destPnt( path.back() ) );
    if ( pathPoints.size() >= 2 )
        line.addFromPoints( pathPoints.data(), pathPoints.size(), closed );
}

ToothID findNearestRingTooth( const std::vector<RealGingiva::RingPoint>& ringPoints, const MR::Vector3f& point )
{
    ToothID nearestTooth;
    float nearestDistSq = std::numeric_limits<float>::max();
    for ( const RealGingiva::RingPoint& ringPoint : ringPoints )
        if ( const float distSq = ( ringPoint.point - point ).lengthSq(); distSq < nearestDistSq )
        {
            nearestDistSq = distSq;
            nearestTooth = ringPoint.tooth;
        }
    return nearestTooth;
}

} // namespace

namespace RealGingiva
{

CrownEdge findCrownEdge( const MR::Mesh& mesh, const MR::FaceBitSet& crownFaces )
{
    const MR::MeshTopology& topology = mesh.topology;
    CrownEdge edge;
    MR::VertBitSet edgeVerts( topology.vertSize() );
    for ( const MR::EdgePath& path : findCrownEdgePaths( topology, crownFaces ) )
    {
        addEdgePath( mesh, path, edge.line );
        for ( const MR::EdgeId e : path )
        {
            edgeVerts.set( topology.org( e ) );
            edgeVerts.set( topology.dest( e ) );
        }
    }
    edge.points.reserve( edgeVerts.count() );
    for ( const MR::VertId v : edgeVerts )
        edge.points.push_back( mesh.points[v] );
    return edge;
}

std::vector<RingPoint> collectRingPoints( const std::vector<MarginRing>& rings, const MR::VertCoords& points )
{
    std::vector<RingPoint> ringPoints;
    for ( const MarginRing& ring : rings )
        for ( const MR::VertId v : ring.verts )
            if ( v < points.size() )
                ringPoints.push_back( { points[v], ring.tooth } );
    return ringPoints;
}

MarginShift measureMarginShift(
    const CrownEdge& before, const CrownEdge& after, const MR::Vector3f& occlusalDir, const float tolerance,
    const std::vector<RingPoint>& ringPoints )
{
    MarginShift shift;
    shift.edgePointCount = int( before.points.size() );
    if ( before.points.empty() || after.line.topology.numValidVerts() == 0 )
        return shift;
    const MR::Vector3f upDir = occlusalDir.normalized();
    std::vector<MR::Vector3f> movedTo( before.points.size() );
    tbb::parallel_for(
        size_t( 0 ), before.points.size(),
        [&]( const size_t i ) { movedTo[i] = MR::findProjectionOnPolyline( before.points[i], after.line ).point; } );
    size_t sunkIndex = before.points.size();
    for ( size_t i = 0; i < before.points.size(); ++i )
    {
        const MR::Vector3f move = movedTo[i] - before.points[i];
        const float distance = move.length();
        if ( distance <= tolerance )
            continue;
        ++shift.movedPointCount;
        shift.maxShift = std::max( shift.maxShift, distance );
        if ( const float sink = -MR::dot( move, upDir ); sink > shift.maxSink )
        {
            shift.maxSink = sink;
            sunkIndex = i;
        }
    }
    if ( sunkIndex < before.points.size() )
        shift.sunkTooth = findNearestRingTooth( ringPoints, before.points[sunkIndex] );
    return shift;
}

FillDepth measureFillDepth(
    const MR::Mesh& before, const MR::FaceBitSet& removedFaces, const MR::Mesh& after, const MR::FaceBitSet& fill,
    const MR::FaceBitSet& crownFaces, const std::vector<RingPoint>& ringPoints )
{
    FillDepth depth;
    const MR::VertBitSet fillVerts = MR::getInnerVerts( after.topology, fill );
    const MR::VertBitSet crownSideVerts = MR::getIncidentVerts( after.topology, fill & crownFaces );
    const MR::MeshPart replacedPart( before, &removedFaces );
    MR::Vector3f deepestCrownPoint;
    MR::Vector3f deepestGingivaPoint;
    for ( const MR::VertId v : fillVerts )
    {
        const auto signedDistance = MR::findSignedDistance( after.points[v], replacedPart );
        if ( !signedDistance || signedDistance->dist >= 0.f )
            continue;
        const bool onCrownSide = crownSideVerts.test( v );
        float& deepest = onCrownSide ? depth.crownDepth : depth.gingivaDepth;
        if ( -signedDistance->dist > deepest )
        {
            deepest = -signedDistance->dist;
            ( onCrownSide ? deepestCrownPoint : deepestGingivaPoint ) = after.points[v];
        }
    }
    if ( depth.crownDepth > 0.f )
        depth.crownTooth = findNearestRingTooth( ringPoints, deepestCrownPoint );
    if ( depth.gingivaDepth > 0.f )
        depth.gingivaTooth = findNearestRingTooth( ringPoints, deepestGingivaPoint );
    return depth;
}

std::string describeMarginShift( const MarginShift& shift )
{
    if ( shift.movedPointCount == 0 )
        return fmt::format( "did not move at any of {} points", shift.edgePointCount );
    std::string description = fmt::format(
        "moved at {} of {} points, by up to {:.2f} mm", shift.movedPointCount, shift.edgePointCount, shift.maxShift );
    if ( shift.sunkTooth.isValid() )
        description +=
            fmt::format( ", sank by up to {:.2f} mm at tooth {}", shift.maxSink, toString( shift.sunkTooth ) );
    return description;
}

} // namespace RealGingiva
