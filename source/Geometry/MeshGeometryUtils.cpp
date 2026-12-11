#include "MeshGeometryUtils.h"

#include "BoundaryConcaveFaces.h"
#include "GeometryDumper.h"

#include "Utils/Logs.h"

#include "MRMesh/MRAABBTreePoints.h"
#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRBox.h"
#include "MRMesh/MRContoursCut.h"
#include "MRMesh/MRDirMax.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFillContour.h"
#include "MRMesh/MRLine3.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshDecimate.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRPlane3.h"
#include "MRMesh/MRPointsProject.h"
#include "MRMesh/MRProjectionMeshAttribute.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"

#include <algorithm>
#include <map>
#include <vector>

// #pragma optimize( "", off )

namespace GeometryUtils
{

namespace
{
// Sorted VertIds of the one-ring neighbours of v; returns false when v has no outgoing edge.
bool collectNeighborVerts( const MR::MeshTopology& t, MR::VertId v, std::vector<MR::VertId>& out )
{
    out.clear();
    const MR::EdgeId e0 = t.edgeWithOrg( v );
    if ( !e0.valid() )
        return false;
    for ( MR::EdgeId e : MR::orgRing( t, e0 ) )
        out.push_back( t.dest( e ) );
    std::sort( out.begin(), out.end() );
    return true;
}

MR::Vector3f averageByNeighbors( const MR::Contour3f& cnt, const int idxAve, int neighbors, bool closed )
{
    if ( !closed )
    {
        if ( idxAve - neighbors < 0 )
        {
            neighbors = idxAve;
        }
        if ( idxAve + neighbors >= cnt.size() )
        {
            neighbors = int( cnt.size() - idxAve - 1 );
        }
    }
    MR::Vector3f result;
    for ( int delta = -neighbors; delta < neighbors + 1; ++delta )
    {
        const size_t idx = ( idxAve + cnt.size() + delta ) % cnt.size();
        result += cnt[idx];
    }
    return result / float( neighbors * 2 + 1 );
}

} // namespace

MR::VertBitSet findSharedTopologyVerts( const MR::Mesh& a, const MR::Mesh& b )
{
    const MR::MeshTopology& ta = a.topology;
    const MR::MeshTopology& tb = b.topology;
    const MR::VertBitSet& validA = ta.getValidVerts();
    const MR::VertBitSet& validB = tb.getValidVerts();

    const size_t n = std::min( validA.size(), validB.size() );
    MR::VertBitSet result( n );

    std::vector<MR::VertId> ra, rb;
    for ( size_t i = 0; i < n; ++i )
    {
        const MR::VertId v{ int( i ) };
        if ( !validA.test( v ) || !validB.test( v ) )
            continue;
        if ( collectNeighborVerts( ta, v, ra ) && collectNeighborVerts( tb, v, rb ) && ra == rb )
            result.set( v );
    }
    return result;
}

void smoothContour( MR::Contour3f& field, const int neighbors, const int steps, bool closed )
{
    const bool repeatsFirstPoint = closed && field.size() > 1 && field.front() == field.back();
    for ( int iter = 0; iter < steps; ++iter )
    {
        std::vector<MR::Vector3f> tmp( field.size() );

        for ( int idx = 0; idx < field.size(); ++idx )
        {
            tmp[idx] = averageByNeighbors( field, idx, neighbors, closed );
        }

        field = tmp;
    }
    // copied onto the first point only when it is that point's repeat: otherwise it is a vertex of its own
    if ( repeatsFirstPoint )
        field.front() = field.back();
}

void smoothContourTaubin( MR::Contour3f& contour, const int iterations, const bool closed )
{
    // toward the mean of a point and its two neighbours: the usual 0.5 / -0.53 toward the mean of the neighbours
    constexpr float cTaubinShrink = 0.75f;
    constexpr float cTaubinInflate = -0.795f;
    MR::Contour3f smoothed( contour.size() );
    for ( int iteration = 0; iteration < iterations; ++iteration )
        for ( const float factor : { cTaubinShrink, cTaubinInflate } )
        {
            for ( int pointIndex = 0; pointIndex < int( contour.size() ); ++pointIndex )
                smoothed[pointIndex] = contour[pointIndex] +
                    ( averageByNeighbors( contour, pointIndex, 1, closed ) - contour[pointIndex] ) * factor;
            contour.swap( smoothed );
        }
}

std::optional<std::vector<MR::MeshTriPoint>> projectContour(
    const MR::MeshPart& m, const MR::Contour3f& points, float maxDistSq )
{
    std::vector<MR::MeshTriPoint> res;
    for ( auto& p : points )
    {
        std::optional<MR::MeshProjectionResult> meshProjRes = m.mesh.projectPoint( p, maxDistSq, m.region );
        if ( meshProjRes )
        {
            res.push_back( meshProjRes.value().mtp( m.mesh.topology ) );
        }
        else
        {
            if ( maxDistSq < FLT_MAX )
            {
                continue;
            }
            return {};
        }
    }
    return res;
}

bool resampleLine( std::vector<MR::Vector3f>& points, size_t targetPointsNum )
{
    if ( targetPointsNum <= 1 )
    {
        return false;
    }
    float length = 0.f;
    size_t initNum = points.size();
    if ( initNum <= 1 )
    {
        return true;
    }
    size_t last_num = initNum - 1;
    bool closed = points[0] == points[last_num];
    for ( size_t i = 1; i < initNum; i++ )
    {
        length += ( points[i - 1] - points[i] ).length();
    }
    float targetSegWidth = length / float( targetPointsNum - 1 );

    float cummulativeSegmentWidth = 0.f;
    std::vector<MR::Vector3f> result;
    result.push_back( points[0] );
    for ( size_t i = 1; i < initNum; i++ )
    {
        auto prevPoint = points[i - 1];
        auto currentPoint = points[i];
        float currentWidth = ( prevPoint - currentPoint ).length();
        while ( cummulativeSegmentWidth + currentWidth > targetSegWidth )
        {
            float hvost = targetSegWidth - cummulativeSegmentWidth;
            result.push_back( prevPoint + ( hvost / currentWidth ) * ( currentPoint - prevPoint ) );
            cummulativeSegmentWidth = 0.f;
            currentWidth -= hvost;
            prevPoint = result.back();
        }
        cummulativeSegmentWidth += currentWidth;
    }
    if ( closed )
    {
        if ( result.size() == targetPointsNum )
            result.back() = points[0];
        else
            result.push_back( points[0] );
    }
    else
    {
        result[0] = points[0];
        result.resize( targetPointsNum );
        result[targetPointsNum - 1] = points[last_num];
    }
    points = result;
    if ( points.size() != targetPointsNum )
    {
        Logs::error( "points.size() != targetPointsNum" );
        return false;
    }
    return true;
}

bool smoothContourOnMesh(
    const MR::MeshPart& m, std::vector<MR::MeshTriPoint>& contour, const SmoothContourOnMeshParams& params,
    bool closed )
{
    if ( closed )
    {
        if ( !MR::same( m.mesh.topology, contour.front(), contour.back() ) )
        {
            Logs::warn( "Start and end points are not equal" );
            return false;
        }
        assert( MR::same( m.mesh.topology, contour.front(), contour.back() ) );
    }
    MR::MeshTriPoint firstMTP = contour.front();
    MR::MeshTriPoint lastMTP = contour.back();
    MR::Contour3f points;
    std::vector<MR::MeshTriPoint> res = contour;

    for ( size_t i = 0; i < params.reprojectIterations; i++ )
    {
        points.clear();
        for ( auto& e : res )
        {
            auto p = m.mesh.triPoint( e );
            points.push_back( p );
        }
        if ( !i && params.resample )
        {
            resampleLine( points, points.size() );
        }
        // the same point written by another edge may differ in the last bit, and smoothContour then takes it apart
        if ( closed )
            points.back() = points.front();
        smoothContour( points, params.neighbors, params.smoothSteps, closed );
        if ( auto projRes = projectContour( m, points ) )
        {
            res = projRes.value();
        }
        else
        {
            return false;
        }
    }

    if ( !closed )
    {
        res.back() = lastMTP;
        res.front() = firstMTP;
    }
    contour = res;
    return true;
}

bool fillMeshHole( MR::Mesh& mesh, const bool leaveLargestHoleUnfilled )
{
    int idx = 0;
    std::vector<MR::EdgeLoop> cycles = MR::findLeftBoundary( mesh.topology );
    if ( leaveLargestHoleUnfilled )
    {
        std::sort( cycles.begin(), cycles.end(), []( const auto& a, const auto& b ) { return a.size() > b.size(); } );
        idx = 1;
    }

    for ( size_t i = idx; i < cycles.size(); i++ )
    {
        MR::EdgeId e = cycles[i].front();
        MR::EdgeId esym = e.sym();
        MR::fillHole( mesh, esym );
    }
    return true;
}

MR::FaceBitSet transferBitSet(
    const MR::Mesh& from, const MR::Mesh& to, const MR::FaceBitSet& facesOnFirstMesh, const float maxDistance )
{
    MR::FaceBitSet res( to.topology.getValidFaces().size(), false );

    const float maxDistanceSq = MR::sqr( maxDistance );
    for ( const MR::FaceId f : facesOnFirstMesh )
    {
        const MR::Vector3f firstMeshCenter = from.triCenter( f );
        if ( auto projRes = to.projectPoint( firstMeshCenter, maxDistanceSq ) )
        {
            res.set( projRes.proj.face );
        }
    }
    return res;
}

float getTopLevel( const MR::Vector3f& topDir, const MR::MeshPart& mp, const MR::AffineXf3f& toothXf )
{
    MR::Vector3f occlusalDirRotated = toothXf.inverse().linearOnly( topDir );
    MR::VertId v = MR::findDirMax( occlusalDirRotated, mp );
    float res = MR::dot( toothXf( mp.mesh.points[v] ), topDir );
    return res;
};

MR::VertId getNearest( const MR::Mesh& m, const MR::Vector3f& p, const MR::VertBitSet& region )
{
    MR::VertId res;
    float minDistSq = FLT_MAX;
    for ( MR::VertId v : region )
    {
        const MR::Vector3f& c = m.points[v];
        float distSq = ( c - p ).lengthSq();

        if ( distSq < minDistSq )
        {
            minDistSq = distSq;
            res = v;
        }
    }
    return res;
}

MR::VertBitSet findVertsCloseTo(
    const MR::VertCoords& candidatePoints, const MR::VertBitSet& candidateVerts, const MR::VertCoords& sourcePoints,
    const MR::VertBitSet& sourceVerts, const float maxDistance )
{
    assert( maxDistance >= 0.f );
    MR::VertBitSet closeVerts( candidateVerts.size() );
    if ( sourceVerts.none() )
        return closeVerts;
    const MR::AABBTreePoints sourceTree( sourcePoints, sourceVerts );
    const float maxDistanceSq = maxDistance * maxDistance;
    MR::BitSetParallelFor(
        candidateVerts,
        [&]( const MR::VertId v )
        {
            // any source inside the limit will do, so the search stops at the first one it meets
            if ( MR::findProjectionOnPoints( candidatePoints[v], sourceTree, maxDistanceSq, nullptr, maxDistanceSq )
                     .vId )
                closeVerts.set( v );
        } );
    return closeVerts;
}

MR::EdgeId getNearest( const MR::Mesh& m, const MR::Vector3f& p, const MR::EdgeLoop& loop )
{
    MR::EdgeId res;
    float minDistSq = FLT_MAX;
    for ( auto& e : loop )
    {
        auto v = m.topology.dest( e );
        auto c = m.points[v];
        float distSq = ( c - p ).lengthSq();

        if ( distSq < minDistSq )
        {
            minDistSq = distSq;
            res = e;
        }
    }
    return res;
}

MR::VertId pickedPointToVert( const MR::PickedPoint& pickedPoint, const MR::Mesh& mesh )
{
    const MR::MeshTriPoint* triPoint = std::get_if<MR::MeshTriPoint>( &pickedPoint );
    if ( !triPoint )
        return {};
    const int vertIdx = triPoint->bary.inVertex();
    if ( vertIdx < 0 )
        return {};
    return triPoint->getWeightedVerts( mesh.topology )[vertIdx].v;
}

MR::VertId findClosestVertOnFaces(
    const MR::Mesh& mesh, const MR::Vector3f& point, const MR::FaceBitSet& faces, const float maxDistance )
{
    const float maxDistanceSq = maxDistance < FLT_MAX ? maxDistance * maxDistance : FLT_MAX;
    const MR::MeshProjectionResult onFaces = MR::findProjection(
        point, mesh, maxDistanceSq, nullptr, 0.f, [&faces]( const MR::FaceId f ) { return faces.test( f ); } );
    return onFaces ? mesh.getClosestVertex( onFaces.mtp( mesh.topology ) ) : MR::VertId{};
}

MR::Vector3f getMassCenter( const MR::Mesh& mesh, const MR::VertBitSet* vbs )
{
    int count = 0;
    MR::Vector3f summ;
    for ( auto i : ( *vbs ) )
    {
        auto p = mesh.points[i];
        summ += p;
        count++;
    }
    if ( !count )
    {
        return {};
    }
    return summ / float( count );
}

MR::Vector3f getMassCenter( const MR::Mesh& mesh, const MR::FaceBitSet* fbs )
{
    const MR::VertBitSet vbs = MR::getIncidentVerts( mesh.topology, *fbs );
    return getMassCenter( mesh, &vbs );
}

MR::MeshTriPoint addBoundaryMeshTriPoint( const MR::Mesh& mesh, std::vector<MR::MeshTriPoint>& contour, bool atTheEnd )
{
    MR::MeshTriPoint endMtp = contour[atTheEnd ? ( contour.size() - 1 ) : 0];
    MR::MeshTriPoint newMTP;
    if ( !endMtp.isBd( mesh.topology ) )
    {
        MR::VertBitSet boundaryVerts = mesh.topology.findBdVerts();
        auto p = mesh.triPoint( endMtp );
        MR::VertId bouVertId = getNearest( mesh, p, boundaryVerts );
        newMTP = { mesh.topology, bouVertId };
        if ( bouVertId.valid() )
        {
            if ( atTheEnd )
                contour.push_back( newMTP );
            else
                contour.insert( contour.begin(), newMTP );
        }
        else
        {
            assert( bouVertId.valid() );
            Logs::error( "Boundary point not found!" );
        }
    }
    return newMTP;
};

bool isClosed( const MR::MeshTopology& topology, const std::vector<MR::MeshTriPoint>& trimline, bool suppressLogs )
{
    // SP:: check if trimline is closed here
    size_t length = trimline.size();
    if ( length < 3 )
    {
        if ( !suppressLogs )
            Logs::error( "Incorrect trimline size = {}. Need minimum 3.", length );
        return false;
    }
    auto e0 = trimline[0];
    auto e1 = trimline[length - 1];
    if ( !MR::same( topology, e0, e1 ) )
    {
        if ( !suppressLogs )
            Logs::error( "Incorrect unclosed Trimline." );
        return false;
    }
    return true;
}

bool isClosed( const MR::MeshTopology& topology, const MR::EdgePath& edgePath )
{
    size_t length = edgePath.size();
    assert( length );
    if ( length < 3 )
    {
        Logs::error( "Incorrect edge path size = {}. Need minimum 3.", length );
        return false;
    }
    auto e0 = edgePath[0];
    auto e1 = edgePath[length - 1];
    auto v0 = topology.org( e0 );
    auto v1 = topology.dest( e1 );
    if ( v0 != v1 )
    {
        return false;
    }
    return true;
}

std::string polylineIsGoodForCutMesh( const MR::Mesh& mesh, const std::vector<MR::MeshTriPoint>& trimline )
{
    std::shared_ptr<MR::Mesh> cutMesh = std::make_shared<MR::Mesh>( mesh );
    if ( !isClosed( mesh.topology, trimline ) )
    {
        return "Polyline is not closed.";
    }

    auto pathWithError = MR::surfaceLineToClosedMeshContour( *cutMesh, trimline );
    if ( !pathWithError.has_value() )
    {
        return "Unable to convert polyline to closed contour.";
    }
    auto path = pathWithError.value();
    if ( path.intersections.empty() )
    {
        return "Failed to convert polyline to closed contour.";
    }
    MR::CutMeshResult cutMeshResult = MR::cutMesh( *cutMesh, { path } );
    if ( cutMeshResult.resultCut.size() != 1 )
    {
        assert( cutMeshResult.resultCut.size() == 1 );
        if ( !cutMeshResult.resultCut.size() )
            return fmt::format( "Unable to subdivided the mesh. SI possible in the polyline." );
        else
            return fmt::format(
                "Mesh subdivided to multiple {} parts. SI possible in the polyline.", cutMeshResult.resultCut.size() );
    }
    return "";
}

MR::Mesh splitTrianglesByClosedTrimLine(
    const MR::Mesh& mesh, const std::vector<MR::MeshTriPoint>& trimline,
    MR::FaceBitSet* exactFacesInsideTrimlineOnOutputMesh )
{
    MR::Mesh splitMesh( mesh );

    if ( !isClosed( mesh.topology, trimline ) )
    {
        return {};
    }

    MR::Box3f trimLineBox;
    for ( auto& mtp : trimline )
    {
        MR::Vector3f p = mesh.triPoint( mtp );
        trimLineBox.include( p );
    }

    auto pathWithError = MR::surfaceLineToClosedMeshContour( splitMesh, trimline );
    if ( !pathWithError.has_value() )
    {
        Logs::error( "Unable to convert TrimLine MeshTriPoints To ClosedContour" );
        assert( pathWithError.has_value() );
        return {};
    }
    auto path = pathWithError.value();
    if ( !path.intersections.size() )
    {
        Logs::error( "Trimline converted to multiple contours. SI possible in the Trimline" );
        assert( path.intersections.size() );
        return {};
    }
    MR::CutMeshResult cutMeshResult = MR::cutMesh( splitMesh, { path } );
    if ( cutMeshResult.resultCut.size() != 1 )
    {
        Logs::error(
            "Mesh subdivided to multiple {} parts. SI possible in the Trimline", cutMeshResult.resultCut.size() );
        assert( cutMeshResult.resultCut.size() == 1 );
        return {};
    }
    MR::EdgePath edgePath = cutMeshResult.resultCut[0];

    MR::VertBitSet boundaryVerts( splitMesh.topology.vertSize() );
    MR::UndirectedEdgeBitSet stopEdges( splitMesh.topology.undirectedEdgeSize() );

    // SP:: check if edgePath is also closed
    if ( !isClosed( splitMesh.topology, edgePath ) )
    {
        Logs::error( "Incorrect EdgePath. Generated edgePath unclosed. Offset not generated" );
        return {};
    }
    size_t length = edgePath.size();
    boundaryVerts.set( splitMesh.topology.org( edgePath[0] ) );
    for ( size_t i = 0; i < length - 1; i++ )
    {
        auto e0 = edgePath[i];
        auto e1 = edgePath[i + 1];
        auto v0 = splitMesh.topology.dest( e0 );
        auto v1 = splitMesh.topology.org( e1 );
        if ( v0 != v1 )
        {
            Logs::error(
                "Incorrect Trimline. Generated edgePath has breaks at e0id = {}. Offset not generated", int( e0 ) );
            return {};
        }
        boundaryVerts.set( v0 );
        if ( i == 0 )
            stopEdges.set( e0 );
        stopEdges.set( e1 );
    }
    auto components = MR::MeshComponents::getAllComponents( splitMesh, MR::MeshComponents::PerEdge, &stopEdges );

    GEOMETRY_DUMPER( false );

    MR::FaceBitSet resultFaces;
    float lowestDimensionsDifference = 1e30f;
    [[maybe_unused]] int nn = 1; // only DUMP_MESH_PART reads it, and it is empty without the dumper
    for ( auto& component : components )
    {
        MR::MeshPart trimPart_( splitMesh, &component );
        DUMP_MESH_PART( trimPart_, std::to_string( nn++ ).c_str() );

        MR::VertBitSet componentVerts = MR::getIncidentVerts( splitMesh.topology, component );
        MR::VertBitSet componentBoundaryVerts = splitMesh.topology.findBdVerts( nullptr, &componentVerts );

        size_t componentBoundaryVertsCount0 = componentBoundaryVerts.count();
        componentBoundaryVerts &= boundaryVerts;
        size_t componentBoundaryVertsCount1 = componentBoundaryVerts.count();
        if ( componentBoundaryVertsCount0 == componentBoundaryVertsCount1 )
        {
            MR::Box3f componentBox = splitMesh.computeBoundingBox( &component );
            float dimensionsDifference = fabs( componentBox.size().x - trimLineBox.size().x ) +
                fabs( componentBox.size().y - trimLineBox.size().y ) +
                fabs( componentBox.size().z - trimLineBox.size().z );

            if ( !resultFaces.count() ||
                 dimensionsDifference <
                     lowestDimensionsDifference ) // choose component, closest by dimentions to trimline
            {
                lowestDimensionsDifference = dimensionsDifference;
                resultFaces = component;
            }
        }
    }

    if ( resultFaces.count() )
    {
        if ( exactFacesInsideTrimlineOnOutputMesh )
        {
            *exactFacesInsideTrimlineOnOutputMesh = resultFaces;
        }
        return splitMesh;
    }

    Logs::info( "Unable to recognise proper component after cut" );
    return {};
}

MR::Mesh cutMeshByClosedTrimLine(
    const MR::Mesh& mesh, const std::vector<MR::MeshTriPoint>& trimline,
    MR::FaceBitSet* wholeFacesInsideTrimlineOnInputMesh )
{
    MR::FaceBitSet exactFacesInsideTrimlineOnOutputMesh;
    MR::Mesh splitMesh = splitTrianglesByClosedTrimLine( mesh, trimline, &exactFacesInsideTrimlineOnOutputMesh );

    if ( exactFacesInsideTrimlineOnOutputMesh.count() )
    {
        MR::Mesh result;
        result.addMeshPart( { splitMesh, &exactFacesInsideTrimlineOnOutputMesh } );
        if ( wholeFacesInsideTrimlineOnInputMesh )
        {
            *wholeFacesInsideTrimlineOnInputMesh = exactFacesInsideTrimlineOnOutputMesh;
            *wholeFacesInsideTrimlineOnInputMesh &= mesh.topology.getValidFaces();
        }
        return result;
    }
    Logs::info( "Unable to recognise proper component after cut" );
    return {};
}

void expandUntil( const MR::MeshTopology& topology, MR::VertBitSet& vbs, size_t atLeastSetNum )
{
    size_t vbsCount = vbs.count();
    while ( vbsCount <= atLeastSetNum )
    {
        MR::expand( topology, vbs );
        if ( vbsCount == vbs.count() )
        {
            break;
        }
        vbsCount = vbs.count();
    }
}

void shrinkUntil( const MR::MeshTopology& topology, MR::VertBitSet& vbs, size_t maxSetNum )
{
    if ( maxSetNum <= 0 )
    {
        vbs.clear();
    }
    size_t vbsCount = vbs.count();
    while ( vbsCount >= maxSetNum )
    {
        MR::shrink( topology, vbs );
        if ( vbsCount == vbs.count() )
        {
            break;
        }
        vbsCount = vbs.count();
    }
}

void shrinkUntil( const MR::MeshTopology& topology, MR::FaceBitSet& fbs, size_t maxSetNum )
{
    if ( maxSetNum <= 0 )
    {
        fbs.clear();
    }
    size_t vbsCount = fbs.count();
    while ( vbsCount >= maxSetNum )
    {
        MR::shrink( topology, fbs );
        if ( vbsCount == fbs.count() )
        {
            break;
        }
        vbsCount = fbs.count();
    }
}

MR::Vector3f getAverageSurfaceNormal( const MR::MeshPart& mp )
{
    MR::Vector3d dir = mp.region ? mp.mesh.dirArea( *mp.region ) : mp.mesh.dirArea();
    return static_cast<MR::Vector3f>( dir.normalized() );
}

MR::Vector3f getAverageSurfaceNormal( const MR::Mesh& mesh, const MR::FaceId f, const int hops )
{
    if ( hops == 0 )
    {
        return mesh.normal( f );
    }
    MR::FaceBitSet fbs( mesh.topology.faceSize() );
    fbs.set( f );
    MR::expand( mesh.topology, fbs, hops );
    return static_cast<MR::Vector3f>( mesh.dirArea( &fbs ).normalized() );
}

bool isEmpty( const MR::MeshPart& mp )
{
    return mp.region ? mp.region->none() : mp.mesh.topology.getValidFaces().empty();
}

MR::VertId getTopVert(
    const MR::Vector3f& dir, const MR::MeshPart& mp,
    const MR::UseAABBTree doUseAABBTree /*= MR::UseAABBTree::YesIfAlreadyConstructed*/ )
{
    return MR::findDirMax( dir, mp, doUseAABBTree );
}

MR::Vector3f getTopPoint(
    const MR::Vector3f& dir, const MR::MeshPart& mp,
    const MR::UseAABBTree doUseAABBTree /*= MR::UseAABBTree::YesIfAlreadyConstructed*/ )
{
    const MR::VertId v = getTopVert( dir, mp, doUseAABBTree );
    return mp.mesh.points[v];
}

MR::VertBitSet getVertsAbovePlane( const MR::MeshPart& mp, const MR::Plane3f& plane )
{
    const MR::VertBitSet& verts =
        mp.region ? MR::getIncidentVerts( mp.mesh.topology, *mp.region ) : mp.mesh.topology.getValidVerts();

    MR::VertBitSet vbvAbove( verts.size(), false );
    MR::BitSetParallelFor(
        verts,
        [&]( const MR::VertId v )
        {
            if ( plane.distance( mp.mesh.points[v] ) > 0.f )
                vbvAbove.set( v, true );
        } );

    return vbvAbove;
}

MR::FaceBitSet getFacesAbovePlane( const MR::MeshPart& mp, const MR::Plane3f& plane )
{
    const MR::VertBitSet vertsAbove = getVertsAbovePlane( mp, plane );
    const MR::FaceBitSet facesAbove = MR::getInnerFaces( mp.mesh.topology, vertsAbove );
    return mp.region ? ( *mp.region & facesAbove ) : facesAbove;
}

MR::Mesh getMeshPartAbovePlane( const MR::MeshPart& mp, const MR::Plane3f& plane )
{
    const MR::FaceBitSet fbvAbove = getFacesAbovePlane( mp, plane );

    MR::Mesh res;
    res.addMeshPart( { mp.mesh, &fbvAbove } );
    return res;
}

MR::VertBitSet getVertsInsideBoundingBox( const MR::MeshPart& mp, const MR::Box3f& box )
{
    const MR::VertBitSet& verts =
        mp.region ? MR::getIncidentVerts( mp.mesh.topology, *mp.region ) : mp.mesh.topology.getValidVerts();

    MR::VertBitSet vertsInside( verts.size(), false );
    MR::BitSetParallelFor(
        verts,
        [&]( const MR::VertId v )
        {
            if ( box.contains( mp.mesh.points[v] ) )
                vertsInside.set( v, true );
        } );

    return vertsInside;
}

MR::FaceBitSet getFacesInsideBoundingBox( const MR::MeshPart& mp, const MR::Box3f& box )
{
    const MR::VertBitSet vertsInside = getVertsInsideBoundingBox( mp, box );
    MR::FaceBitSet facesInside = MR::getInnerFaces( mp.mesh.topology, vertsInside );

    if ( mp.region )
        facesInside &= *mp.region;

    return facesInside;
}

MR::Mesh makeCircle( const MR::Vector3f& center, const MR::Vector3f& normal, const float radius, const int pointsCount )
{
    MR::Mesh mesh;

    assert( pointsCount > 0 );
    assert( radius > 0.0f );

    const auto [axisX, axisY] = normal.perpendicular();

    std::vector<MR::Vector3f> circlePoints;
    circlePoints.reserve( pointsCount );

    const float angleStep = 2.0f * MR::PI_F / pointsCount;

    for ( int i = 0; i < pointsCount; ++i )
    {
        const float angle = i * angleStep;
        const MR::Vector3f point = center + radius * ( axisX * std::cos( angle ) + axisY * std::sin( angle ) );
        circlePoints.push_back( point );
    }
    circlePoints.push_back( circlePoints.front() );

    auto e =
        mesh.addSeparateContours( std::vector<std::vector<MR::Vector3f>>{ std::vector<MR::Vector3f>{ circlePoints } } );
    MR::fillHoleTrivially( mesh, e );

    return mesh;
}

float getAverageEdgeLength( const MR::MeshPart& mp )
{
    const MR::MeshTopology& topology = mp.mesh.topology;
    const MR::FaceBitSet& region = mp.region ? *mp.region : topology.getValidFaces();
    assert( region.any() );

    const MR::EdgeBitSet boundaryEdges = topology.findLeftBdEdges();

    float length = 0.f;
    int count = 0;
    for ( const MR::FaceId f : region )
    {
        MR::EdgeId e = topology.edgeWithLeft( f );
        if ( e.valid() && !boundaryEdges.test( e ) )
        {
            count++;
            length += mp.mesh.edgeLength( e );
        }
    }

    assert( count > 0 );
    return count > 0 ? length / float( count ) : 0.f;
}

MR::VertId getTopVertInMeshVertPart( const MR::Vector3f& dir, const MR::MeshVertPart& mp )
{
    if ( !mp.region )
    {
        return getTopVert( dir, { mp.mesh } );
    }
    MR::VertId maxId;
    float maxLevel = -FLT_MAX;
    for ( const auto& v : *mp.region )
    {
        auto p = mp.mesh.points[v];
        float c_level = MR::dot( dir, p );
        if ( maxLevel < c_level )
        {
            maxLevel = c_level;
            maxId = v;
        }
    }
    return maxId;
}

size_t getTopIndex( const MR::Vector3f& dir, const std::vector<MR::Vector3f>& line, const MR::BitSet* i_region )
{
    size_t length = line.size();

    MR::BitSet region;
    if ( i_region )
        region = *i_region;
    else
        region.set( 0, length, true );

    size_t maxId = length + 1; // SP:: init with incorrect value
    float maxLevel = -FLT_MAX;
    for ( const auto& i : region )
    {
        auto p = line[i];
        float c_level = MR::dot( dir, p );
        if ( maxLevel < c_level )
        {
            maxLevel = c_level;
            maxId = i;
        }
    }
    return maxId;
}

MR::FaceMap associateMeshFaces( const MR::Mesh& oldMesh, const MR::Mesh& newMesh, const float maxFacesDistance )
{
    MR::FaceMap newToOld;
    MR::ProjectAttributeParams params;
    oldMesh.getAABBTree();
    newMesh.getAABBTree();
    const float maxFacesDistanceSq = maxFacesDistance * maxFacesDistance;
    newToOld.resize( newMesh.topology.getValidFaces().size() );
    MR::projectFaceAttribute(
        newMesh, oldMesh,
        [&newToOld,
         maxFacesDistanceSq]( const MR::FaceId& newFaceId, const MR::MeshProjectionResult& oldMeshProjection )
        {
            if ( oldMeshProjection.distSq <= maxFacesDistanceSq )
            {
                newToOld[newFaceId] = oldMeshProjection.proj.face;
            }
        },
        params );
    return newToOld;
}

MR::FaceBitSet findNewFaces( const MR::FaceMap& newToOld, const MR::FaceBitSet& oldFaces )
{
    MR::FaceBitSet newFaces;
    for ( int i = 0; i < newToOld.size(); ++i )
    {
        MR::FaceId f{ i };
        if ( oldFaces.test( newToOld[f] ) )
            newFaces.autoResizeSet( f );
    }
    return newFaces;
}

std::vector<MR::MeshTriPoint> remapMeshTriPoints(
    const std::vector<MR::MeshTriPoint>& trimline, const MR::Mesh& oldMesh, const MR::Mesh& newMesh )
{
    std::vector<MR::MeshTriPoint> result;
    result.reserve( trimline.size() );
    for ( const auto& mtp : trimline )
    {
        const MR::Vector3f triPt = oldMesh.triPoint( mtp );
        const auto projRes = newMesh.projectPoint( triPt );
        if ( !projRes )
        {
            Logs::warn( "remapMeshTriPoints: cannot project point {} {} {}", triPt.x, triPt.y, triPt.z );
        }
        else
        {
            result.push_back( projRes.mtp( newMesh.topology ) );
        }
    }
    return result;
}

// get boundary faces bitset, i.e. FaceBitSet of faces which locate on a object boundary.
MR::FaceBitSet getFaceOnBoundary( const MR::MeshTopology& topology, const MR::FaceBitSet& region )
{
    const auto boundaryRegions = MR::findLeftBoundary( topology, region );
    MR::FaceBitSet facesOnBoundary( topology.lastValidFace() + 1 );
    for ( const auto& br : boundaryRegions )
    {
        for ( auto edgeId : br )
        {
            if ( auto l = topology.left( edgeId ) )
                facesOnBoundary.set( l, true );
            if ( auto r = topology.right( edgeId ) )
                facesOnBoundary.set( r, true );
        }
    }
    return facesOnBoundary;
}

MR::FaceBitSet shrinkFromBoundary( const MR::MeshTopology& topology, int hops )
{
    MR::FaceBitSet region = getFaceOnBoundary( topology, topology.getValidFaces() );
    if ( hops > 1 )
        expand( topology, region, hops - 1 ); // the one shrink occurs in getFaceOnBoundary =>  hops - 1
    topology.flip( region );
    return region;
}

MR::FaceBitSet getMeshBoundaryRegion(
    const MR::Mesh& mesh, const int shrinkHops, const BoundaryConcaveFacesParams* concaveParams )
{
    if ( concaveParams )
    {
        MR::FaceBitSet concaveFaces = getBoundaryConcaveFaces( mesh, *concaveParams );
        MR::FaceBitSet result = mesh.topology.getValidFaces();
        result -= concaveFaces;
        return result;
    }

    return shrinkFromBoundary( mesh.topology, shrinkHops );
}

MR::FaceBitSet getLargestPartByArea( const MR::Mesh& mesh, const MR::FaceBitSet& region )
{
    return MR::MeshComponents::getLargestComponent( { mesh, &region } );
}

MR::FaceBitSet getFacesWithNormalAlongDir(
    const MR::MeshPart& mp, const MR::Vector3f& dir, const float thresholdDot, const bool doGetLargestComponent )
{
    const MR::FaceBitSet& allFaces = mp.mesh.topology.getValidFaces();
    const MR::FaceBitSet facesToCheck = mp.region ? *mp.region : allFaces;

    MR::FaceBitSet res( allFaces.size(), false );
    MR::BitSetParallelFor(
        facesToCheck,
        [&]( const MR::FaceId f )
        {
            if ( MR::dot( mp.mesh.normal( f ), dir ) > thresholdDot )
                res.set( f, true );
        } );

    return doGetLargestComponent ? getLargestPartByArea( mp.mesh, res ) : res;
}

MR::VertId findClosestVertToDirectedRayInPlane(
    const MR::Line3f& ray, const MR::MeshVertPart& mp, const MR::Plane3f& plane )
{
    MR::VertId vRes;
    float drSqMin = FLT_MAX;
    const MR::VertBitSet vbs = mp.region ? *mp.region : mp.mesh.topology.getValidVerts();
    for ( const MR::VertId v : vbs )
    {
        const auto pt = plane.project( mp.mesh.points[v] );
        const auto ptProj = plane.project( ray.project( pt ) );
        const float drSq = ( pt - ptProj ).lengthSq();
        const float dotProduct = MR::dot( ptProj - ray.p, ray.d );
        if ( drSq < drSqMin && dotProduct > 0.f )
        {
            drSqMin = drSq;
            vRes = v;
        }
    }
    return vRes;
}

MR::EdgeLoops getAllRightBoundaries( const MR::MeshPart& mp )
{
    return MR::findRightBoundary( mp.mesh.topology, mp.region );
}

MR::EdgeLoop getLargestRightBoundary( const MR::MeshPart& mp )
{
    MR::EdgeLoops holes = getAllRightBoundaries( mp );
    if ( holes.empty() )
        return {};

    return *std::ranges::max_element(
        holes, []( const MR::EdgeLoop& a, const MR::EdgeLoop& b ) { return a.size() < b.size(); } );
}

MR::EdgeLoops getAllRightBoundariesExceptLargest( const MR::MeshPart& mp )
{
    MR::EdgeLoops holes = getAllRightBoundaries( mp );
    if ( holes.empty() )
        return {};

    auto largestIt = std::ranges::max_element(
        holes, []( const MR::EdgeLoop& a, const MR::EdgeLoop& b ) { return a.size() < b.size(); } );
    holes.erase( largestIt );

    return holes;
}

void floodFillHolesInsideRegion( const MR::Mesh& mesh, const MR::EdgeLoops& holes, MR::FaceBitSet& region )
{
    for ( const MR::EdgeLoop& hole : holes )
    {
        // possible issues if a tunnel exists (e.g. the whole mesh might be selected),
        // and you have to control it manually !!
        region |= MR::fillContourLeft( mesh.topology, hole );
    }
}

void floodFillHolesExceptLargestInsideRegion( const MR::Mesh& mesh, MR::FaceBitSet& region )
{
    const MR::EdgeLoops holes = getAllRightBoundariesExceptLargest( { mesh, &region } );
    floodFillHolesInsideRegion( mesh, holes, region );
}

void floodFillHolesInsideRegion( const MR::Mesh& mesh, MR::FaceBitSet& region )
{
    const MR::EdgeLoops holes = getAllRightBoundaries( { mesh, &region } );
    floodFillHolesInsideRegion( mesh, holes, region );
}

void expandShrinkWithIntermediateFloodFillHoles(
    const MR::Mesh& mesh, MR::FaceBitSet& region, const int expand, const int shrink )
{
    MR::expand( mesh.topology, region, expand );
    floodFillHolesExceptLargestInsideRegion( mesh, region );
    MR::shrink( mesh.topology, region, shrink );
}

VertAndCoord findMinVertAndCoord( const MR::Mesh& m, const MR::Vector3f& dir )
{
    const MR::VertId bottomVert = MR::findDirMax( -dir, m );
    assert( bottomVert.valid() );
    const float bottomCoord = MR::dot( m.points[bottomVert], dir.normalized() );
    return { bottomVert, bottomCoord };
}

MR::Vector3f getMeshPartCenter( const MR::MeshPart& mp, const MeshCenterType centerType /*= MeshCenterType::BBox*/ )
{
    if ( mp.region )
    {
        MR::Mesh part;
        part.addMeshPart( mp );

        switch ( centerType )
        {
        case MeshCenterType::BBox:
            return part.findCenterFromBBox();
        case MeshCenterType::Points:
            return part.findCenterFromPoints();
        case MeshCenterType::Faces:
            return part.findCenterFromFaces();
        default:
            return part.findCenterFromBBox();
        }
    }
    else
    {
        switch ( centerType )
        {
        case MeshCenterType::BBox:
            return mp.mesh.findCenterFromBBox();
        case MeshCenterType::Points:
            return mp.mesh.findCenterFromPoints();
        case MeshCenterType::Faces:
            return mp.mesh.findCenterFromFaces();
        default:
            return mp.mesh.findCenterFromBBox();
        }
    }
}

MR::Mesh trimWithPlaneEasy( const MR::Mesh& inMesh, const MR::Plane3f& plane, const float decimateMaxError )
{
    MR::Mesh mesh = inMesh;
    MR::FaceBitSet facesBelowBasePlane( mesh.topology.getValidFaces().size(), false );
    MR::BitSetParallelFor(
        mesh.topology.getValidFaces(),
        [&]( const MR::FaceId f )
        {
            MR::VertId verts[3];
            mesh.topology.getTriVerts( f, verts );
            for ( int i = 0; i < 3; ++i )
            {
                const MR::VertId v = verts[i];
                if ( plane.distance( mesh.points[v] ) > 0 ) // if at least one vert is below the plane
                {
                    facesBelowBasePlane.set( f, true );
                    break;
                }
            }
        } );

    if ( facesBelowBasePlane.any() )
    {
        mesh.deleteFaces( facesBelowBasePlane );
        mesh.pack();
    }

    // now inner mesh is completely above the bottom plane
    // and we have to delete all triangles all three vertices of which are boundary

    {
        const MR::VertBitSet innerBoundaryVerts = mesh.topology.findBdVerts();
        MR::FaceBitSet facesToDelete( mesh.topology.getValidFaces().size(), false );
        MR::BitSetParallelFor(
            mesh.topology.getValidFaces(),
            [&]( const MR::FaceId f )
            {
                bool allAreBoundary = true;
                MR::VertId verts[3];
                mesh.topology.getTriVerts( f, verts );
                for ( int i = 0; i < 3; ++i )
                {
                    if ( !innerBoundaryVerts.test( verts[i] ) )
                    {
                        allAreBoundary = false;
                        break;
                    }
                }

                if ( allAreBoundary )
                    facesToDelete.set( f, true );
            } );

        if ( facesToDelete.any() )
        {
            mesh.deleteFaces( facesToDelete );
            mesh.pack();
        }
    }

    if ( decimateMaxError != FLT_MAX )
    {
        // since offset operation produces lots of degenerate triangles
        MR::DecimateSettings decimParams;
        decimParams.maxError = decimateMaxError;

        MR::decimateMesh( mesh, decimParams );
        mesh.invalidateCaches();
    }

    // EK: maybe apply smoothContourKeepVolume to relax the contour

    const MR::VertBitSet innerBoundaryVerts = mesh.topology.findBdVerts();
    MR::BitSetParallelFor(
        innerBoundaryVerts,
        [&]( const MR::VertId v )
        {
            MR::Vector3f& pt = mesh.points[v];
            pt = plane.project( pt );
        } );

    mesh.invalidateCaches();

    return mesh;
}

bool stitchBorder( MR::Mesh& m, MR::FaceBitSet* outNewFaces )
{
    std::vector<MR::EdgeLoop> boundaryCycles = MR::findLeftBoundary( m.topology );
    if ( boundaryCycles.size() != 2 )
    {
        Logs::error(
            "boundaryCycles.size() == {}, expect 2. We are going to sticth two borders. We need two borders to stitch",
            boundaryCycles.size() );
        assert( boundaryCycles.size() == 2 );
        return false;
    }
    if ( boundaryCycles.front().empty() )
    {
        Logs::error( "Front boundary cycle is empty" );
        return false;
    }
    MR::StitchHolesParams params;
    params.outNewFaces = outNewFaces;
    params.metric = MR::getEdgeLengthStitchMetric( m );
    return MR::stitchHoles( m, params );
};

} // namespace GeometryUtils
