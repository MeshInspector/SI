#pragma once
#include "exports.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRPolyline.h"

#include <utility>
#include <vector>

namespace PolylineUtils
{

GEOMETRY_API MR::Polyline3 makePolylineFromContour( const MR::Contour3f& contour, const bool closed );

GEOMETRY_API MR::Polyline3 makeClosedPolylineFromEdgeLoop( const MR::Mesh& mesh, const MR::EdgeLoop& loop );

GEOMETRY_API MR::Polyline3 makePolylineFromEdges( const MR::Mesh& mesh, const MR::UndirectedEdgeBitSet& uebs );
GEOMETRY_API MR::Polyline3 makePolylineFromEdges( const MR::Mesh& mesh, const MR::EdgeBitSet& ebs );

/// Open polyline: shaft from `point` along normalized `direction` for `length`, plus chevron at the tip (used by
/// `GeometryDumper::dumpDirection`). Caller should call `poly.invalidateCaches()` after the last append.
GEOMETRY_API void appendDirectionArrowToPolyline(
    MR::Polyline3& poly, const MR::Vector3f& direction, const MR::Vector3f& point, float length );

GEOMETRY_API bool isEmpty( const MR::Polyline3& poly );
GEOMETRY_API bool isEmpty( const MR::Polyline2& poly2 );

/// Sum of mesh edge lengths along an ordered EdgeLoop.
GEOMETRY_API float edgeLoopPerimeter( const MR::Mesh& mesh, const MR::EdgeLoop& loop );

/// Ordered vertex ids along an EdgeLoop using `topology.org(e)` per edge.
GEOMETRY_API std::vector<MR::VertId> edgeLoopVertsOrdered( const MR::Mesh& mesh, const MR::EdgeLoop& loop );

/// Even-odd ray-casting point-in-polygon (2D); polygon is a closed (x,y) sequence. Returns false for < 3 vertices.
GEOMETRY_API bool pointInPolygon2D( const std::vector<std::pair<float, float>>& poly, float x, float y );

} // namespace PolylineUtils
