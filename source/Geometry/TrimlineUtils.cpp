#include "TrimlineUtils.h"

#include "AngleUtils.h"

#include "Utils/Logs.h"

#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRSurfacePath.h"

namespace
{

void cleanCutPath( const MR::MeshTopology& topo, MR::SurfacePath& result )
{
    if ( !result.size() )
    {
        return;
    }
    MR::SurfacePath pathRes;
    pathRes.push_back( result[0] );
    size_t length = result.size();
    for ( size_t i = 1; i < length; i++ )
    {
        MR::EdgePoint ep0 = result[i - 1];
        MR::EdgePoint ep1 = result[i];
        if ( ep0.inVertex() && ep1.inVertex() && ep0.inVertex( topo ) == ep1.inVertex( topo ) )
        {
            // Logs::warn( "Duplicated edge points removed with same vertex {}", int( ep1.inVertex( topo ) ) );
            continue;
        }
        pathRes.push_back( ep1 );
    }
    result = pathRes;
}

float turnAngleDegAt( const std::vector<MR::VertId>& keyVerts, const MR::Mesh& mesh, const size_t idx )
{
    const size_t count = keyVerts.size();
    const MR::Vector3f& point = mesh.points[keyVerts[idx]];
    const MR::Vector3f toPrev = mesh.points[keyVerts[( idx + count - 1 ) % count]] - point;
    const MR::Vector3f toNext = mesh.points[keyVerts[( idx + 1 ) % count]] - point;
    // a point repeating its neighbour turns the line all the way back
    return toPrev.lengthSq() > 0.f && toNext.lengthSq() > 0.f ? radToDeg( MR::angle( toPrev, toNext ) ) : 0.f;
}

// three points is the least a closed line can have
size_t leastKeptCount( const size_t keyCount, const size_t maxDropped )
{
    return std::max( keyCount - std::min( maxDropped, keyCount ), size_t( 3 ) );
}

// the point itself unless it is fixed, else its loose neighbour; nothing inside a fixed run
std::optional<size_t> findDroppableAt(
    const std::vector<MR::VertId>& keyVerts, const MR::VertBitSet& fixedVerts, const size_t idx )
{
    const size_t count = keyVerts.size();
    const size_t prevIdx = ( idx + count - 1 ) % count;
    const size_t nextIdx = ( idx + 1 ) % count;
    std::optional<size_t> droppableIdx;
    if ( !fixedVerts.test( keyVerts[idx] ) )
        droppableIdx = idx;
    else if ( !fixedVerts.test( keyVerts[prevIdx] ) )
        droppableIdx = prevIdx;
    else if ( !fixedVerts.test( keyVerts[nextIdx] ) )
        droppableIdx = nextIdx;
    return droppableIdx;
}

} // namespace

namespace TrimlineUtils
{

void dropSharpTurns(
    std::vector<MR::VertId>& keyVerts, const MR::Mesh& mesh, const float minTurnAngleDeg, const size_t maxDropped )
{
    if ( !( minTurnAngleDeg > 0.f ) )
        return;
    const size_t leastKept = leastKeptCount( keyVerts.size(), maxDropped );
    while ( keyVerts.size() > leastKept )
    {
        const size_t count = keyVerts.size();
        size_t sharpestIdx = count;
        float sharpestAngle = minTurnAngleDeg;
        for ( size_t idx = 0; idx < count; ++idx )
        {
            const float angle = turnAngleDegAt( keyVerts, mesh, idx );
            if ( angle < sharpestAngle )
            {
                sharpestAngle = angle;
                sharpestIdx = idx;
            }
        }
        if ( sharpestIdx == count )
            break;
        // one at a time: dropping a spike changes the angles of both its neighbours
        keyVerts.erase( keyVerts.begin() + sharpestIdx );
    }
}

size_t dropSharpTurnsBesideFixed(
    std::vector<MR::VertId>& keyVerts, const MR::VertBitSet& fixedVerts, const MR::Mesh& mesh,
    const float minTurnAngleDeg, const size_t maxDropped )
{
    if ( !( minTurnAngleDeg > 0.f ) )
        return 0;
    const size_t initialCount = keyVerts.size();
    const size_t leastKept = leastKeptCount( initialCount, maxDropped );
    while ( keyVerts.size() > leastKept )
    {
        std::optional<size_t> droppedIdx;
        float sharpestAngle = minTurnAngleDeg;
        for ( size_t idx = 0; idx < keyVerts.size(); ++idx )
        {
            const std::optional<size_t> droppableIdx = findDroppableAt( keyVerts, fixedVerts, idx );
            if ( !droppableIdx )
                continue;
            const float angle = turnAngleDegAt( keyVerts, mesh, idx );
            if ( angle < sharpestAngle )
            {
                sharpestAngle = angle;
                droppedIdx = droppableIdx;
            }
        }
        if ( !droppedIdx )
            break;
        keyVerts.erase( keyVerts.begin() + *droppedIdx );
    }
    return initialCount - keyVerts.size();
}

MR::SurfacePath getShortestPath(
    const MR::Mesh& mesh, const std::vector<MR::MeshTriPoint>& keyPoints, const MR::FaceBitSet& excludedFaces,
    bool closed )
{
    const auto& topo = mesh.topology;
    const MR::FaceBitSet region = mesh.topology.getValidFaces() - excludedFaces;
    MR::SurfacePath result;
    int keyPointsSize = (int)keyPoints.size();
    if ( keyPointsSize < 2 )
        return {};
    if ( !closed )
        --keyPointsSize;
    // the segments are independent, so they are found in parallel and joined in order below
    std::vector<MR::Expected<MR::SurfacePath, MR::PathError>> segments( keyPointsSize );
    MR::ParallelFor(
        0, keyPointsSize,
        [&]( const int idx )
        {
            const MR::MeshTriPoint& vStart = keyPoints[idx];
            const MR::MeshTriPoint& vFinish = keyPoints[( idx + 1 ) % keyPoints.size()];
            if ( vStart != vFinish )
                segments[idx] = MR::computeSurfacePath( { mesh, &region }, vStart, vFinish );
        } );
    for ( int idx = 0; idx < keyPointsSize; ++idx )
    {
        const MR::MeshTriPoint vStart = keyPoints[idx];
        const MR::MeshTriPoint vFinish = keyPoints[( idx + 1 ) % keyPoints.size()];
        if ( vStart == vFinish )
        {
            continue;
        }
        if ( auto e = vStart.onEdge( topo ) )
        {
            result.push_back( e );
        }
        const auto& expectedResultWithError = segments[idx];
        if ( !expectedResultWithError.has_value() )
        {
            return {};
        }
        const MR::SurfacePath segment = expectedResultWithError.value();
        if ( segment.empty() )
        {
            Logs::warn(
                "No path {} -> {}", int( mesh.topology.org( vStart.e ) ), int( mesh.topology.org( vFinish.e ) ) );
            MR::MeshTriPoint v0 = vStart;
            MR::MeshTriPoint v1 = vFinish;
            if ( MR::fromSameTriangle( topo, v0, v1 ) )
            {
                Logs::debug(
                    "MeshTriPoints on the same triangle, so unable to build EdgePoint's path between tripoints inside one triangle" );
                Logs::debug(
                    "v0 inVertex = {}, onEdge = {} : {}", int( v0.inVertex( topo ) ), int( v0.onEdge( topo ).e ),
                    v0.onEdge( topo ).a.a );
                Logs::debug(
                    "v1 inVertex = {}, onEdge = {} : {}", int( v1.inVertex( topo ) ), int( v1.onEdge( topo ).e ),
                    v1.onEdge( topo ).a.a );
                MR::EdgePoint ep0 = v0.onEdge( topo );
                MR::EdgePoint ep1 = v1.onEdge( topo );
                if ( ep1 && !MR::same( topo, ep0, ep1 ) )
                {
                    result.push_back( vFinish.onEdge( topo ) );
                    Logs::debug( "They are both on edges, but they are not the same. Push second to the result" );
                    continue;
                }
                // We jsut skip this if they are same or inside one triangle internally
                continue;
            }
            return {};
        }
        result.insert( result.end(), segment.begin(), segment.end() );
        if ( auto e = vFinish.onEdge( topo ) )
        {
            result.push_back( e );
        }
    }
    if ( closed )
    {
        MR::EdgePoint firstEdgePoint = result[0];
        MR::EdgePoint lastEdgePoint = result[result.size() - 1];

        if ( !MR::same( topo, firstEdgePoint, lastEdgePoint ) )
        {
            result.push_back( firstEdgePoint.sym() );
        }
    }

    cleanCutPath( mesh.topology, result );
    return result;
}

MR::EdgeLoop getShortestEdgePath(
    const MR::Mesh& mesh, const std::vector<MR::MeshTriPoint>& keyPoints, const float loopLenLim, bool closed )
{
    std::vector<MR::VertId> keyVerts;
    for ( int idx = 0; idx < keyPoints.size(); ++idx )
    {
        if ( !keyPoints[idx].valid() )
        {
            return {};
        }
        keyVerts.push_back( mesh.getClosestVertex( keyPoints[idx] ) );
    }
    return getShortestEdgePath( mesh, keyVerts, loopLenLim, closed );
}

MR::EdgeLoop getShortestEdgePath(
    const MR::Mesh& mesh, const std::vector<MR::VertId>& keyVerts, const float loopLenLim, bool closed )
{
    MR::EdgeLoop result;
    int last = (int)keyVerts.size();
    if ( !closed )
        --last;
    for ( int idx = 0; idx < last; ++idx )
    {
        const MR::VertId vStart = keyVerts[idx];
        const MR::VertId vFinish = keyVerts[( idx + 1 ) % keyVerts.size()];
        if ( vStart == vFinish )
        {
            continue;
        }

        const MR::EdgePath segment = MR::buildShortestPath( mesh, vStart, vFinish, loopLenLim );
        if ( segment.empty() )
        {
            Logs::warn( "No path {} -> {}", int( vStart ), int( vFinish ) );
            return {};
        }
        result.insert( result.end(), segment.begin(), segment.end() );
    }

    return result;
}

} // namespace TrimlineUtils
