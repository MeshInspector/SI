#include "PolylineUtils.h"

#include "ContourUtils.h"

#include "MRMesh/MRVector3.h"

namespace PolylineUtils
{

void appendDirectionArrowToPolyline(
    MR::Polyline3& poly, const MR::Vector3f& direction, const MR::Vector3f& point, float length )
{
    const MR::Vector3f dir = direction.normalized();

    MR::Contour3f pts;
    pts.reserve( 6 );
    pts.emplace_back( point );
    pts.emplace_back( point + dir * length );

    const MR::Vector3f perpendicular = dir.perpendicular().first;

    const float cArrowLength = 0.05f * length;
    pts.emplace_back( point + dir * ( length - cArrowLength ) + perpendicular * cArrowLength );
    pts.emplace_back( point + dir * length );
    pts.emplace_back( point + dir * ( length - cArrowLength ) - perpendicular * cArrowLength );
    pts.emplace_back( point + dir * length );

    poly.addFromPoints( pts.data(), pts.size(), false );
}

MR::Polyline3 makePolylineFromContour( const MR::Contour3f& contour, const bool closed )
{
    MR::Polyline3 poly;
    poly.addFromPoints( contour.data(), contour.size(), closed );
    poly.invalidateCaches();
    return poly;
}

MR::Polyline3 makeClosedPolylineFromEdgeLoop( const MR::Mesh& mesh, const MR::EdgeLoop& loop )
{
    return makePolylineFromContour( ContourUtils::edgePathToContour( mesh, loop ), true );
}

MR::Polyline3 makePolylineFromEdges( const MR::Mesh& mesh, const MR::UndirectedEdgeBitSet& uebs )
{
    if ( uebs.none() )
        return {};

    MR::Polyline3 poly;

    for ( MR::UndirectedEdgeId ue : uebs )
    {
        MR::EdgeId e{ ue };
        if ( !mesh.topology.hasEdge( e ) )
            continue;

        MR::Vector3f pts[2] = { mesh.orgPnt( e ), mesh.destPnt( e ) };
        poly.addFromPoints( pts, 2, false );
    }

    poly.invalidateCaches();
    return poly;
}

MR::Polyline3 makePolylineFromEdges( const MR::Mesh& mesh, const MR::EdgeBitSet& ebs )
{
    if ( ebs.none() )
        return {};

    MR::Polyline3 poly;

    MR::UndirectedEdgeBitSet visited( mesh.topology.undirectedEdgeSize() );

    for ( MR::EdgeId e : ebs )
    {
        if ( !mesh.topology.hasEdge( e ) )
            continue;

        MR::UndirectedEdgeId ue = e.undirected();
        if ( visited.test( ue ) )
            continue;

        visited.set( ue );

        MR::Vector3f pts[2] = { mesh.orgPnt( e ), mesh.destPnt( e ) };
        poly.addFromPoints( pts, 2, false );
    }

    poly.invalidateCaches();
    return poly;
}

bool isEmpty( const MR::Polyline3& poly )
{
    return poly.topology.numValidVerts() == 0;
}

bool isEmpty( const MR::Polyline2& poly2 )
{
    return poly2.topology.numValidVerts() == 0;
}

float edgeLoopPerimeter( const MR::Mesh& mesh, const MR::EdgeLoop& loop )
{
    float sum = 0.f;
    for ( MR::EdgeId e : loop )
        sum += mesh.edgeLength( e );
    return sum;
}

std::vector<MR::VertId> edgeLoopVertsOrdered( const MR::Mesh& mesh, const MR::EdgeLoop& loop )
{
    std::vector<MR::VertId> out;
    out.reserve( loop.size() );
    for ( MR::EdgeId e : loop )
        out.push_back( mesh.topology.org( e ) );
    return out;
}

bool pointInPolygon2D( const std::vector<std::pair<float, float>>& poly, float x, float y )
{
    if ( poly.size() < 3 )
        return false;
    bool inside = false;
    const size_t n = poly.size();
    for ( size_t i = 0, j = n - 1; i < n; j = i++ )
    {
        const float xi = poly[i].first;
        const float yi = poly[i].second;
        const float xj = poly[j].first;
        const float yj = poly[j].second;
        // Strict `(yi > y) != (yj > y)` guarantees yi != yj when the ray-edge intersection is evaluated,
        // so `yj - yi` is non-zero - no epsilon needed.
        const bool intersect = ( yi > y ) != ( yj > y ) && x < ( xj - xi ) * ( y - yi ) / ( yj - yi ) + xi;
        if ( intersect )
            inside = !inside;
    }
    return inside;
}

} // namespace PolylineUtils
