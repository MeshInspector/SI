#pragma once
#include "exports.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRDirMax.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFaceFace.h"
#include "MRMesh/MRPointOnObject.h"
#include "MRMesh/MRPolyline.h"

#include <optional>

namespace MR
{
struct Mesh;
}

namespace GeometryUtils
{
// For some objects (jaw scan, crown), we do not wanna fill the largest hole
GEOMETRY_API bool fillMeshHole( MR::Mesh& mesh, const bool leaveLargestHoleUnfilled = false );

// Transfer faces from one mesh(from) to another(to) via points projection
//
GEOMETRY_API MR::FaceBitSet transferBitSet(
    const MR::Mesh& from, const MR::Mesh& to, const MR::FaceBitSet& facesOnFirstMesh,
    const float maxDistance = FLT_MAX );

// Vertices whose one-ring neighbours (by VertId) are identical in both meshes, i.e. the shared-topology
// region. Requires the meshes to share VertId numbering (one derived from the other by point deformation).
GEOMETRY_API MR::VertBitSet findSharedTopologyVerts( const MR::Mesh& a, const MR::Mesh& b );

GEOMETRY_API float getTopLevel( const MR::Vector3f& topDir, const MR::MeshPart& mp, const MR::AffineXf3f& toothXf );
GEOMETRY_API bool resampleLine( std::vector<MR::Vector3f>& points, size_t targetPointsNum );
// A closed contour may repeat its first point at its end or not.
GEOMETRY_API void smoothContour( MR::Contour3f& field, const int neighbors, const int steps, bool closed = true );
// Taubin passes along a contour, which smooth it without shrinking it; an open one keeps its ends.
GEOMETRY_API void smoothContourTaubin( MR::Contour3f& contour, int iterations, bool closed );
GEOMETRY_API std::optional<std::vector<MR::MeshTriPoint>> projectContour(
    const MR::MeshPart&, const MR::Contour3f&, float maxDistSq = FLT_MAX );

struct SmoothContourOnMeshParams
{
    int reprojectIterations = 1;
    int neighbors = 1;
    int smoothSteps = 1;
    bool resample = false;
    MLHELPERS_REFLECTED((reprojectIterations)(neighbors)(smoothSteps))
};
GEOMETRY_API bool smoothContourOnMesh(
    const MR::MeshPart& m, std::vector<MR::MeshTriPoint>& contour, const SmoothContourOnMeshParams& params = {},
    bool closed = true );

GEOMETRY_API MR::VertId getNearest( const MR::Mesh& m, const MR::Vector3f& p, const MR::VertBitSet& region );
GEOMETRY_API MR::EdgeId getNearest( const MR::Mesh& m, const MR::Vector3f& p, const MR::EdgeLoop& loop );
// The verts of candidateVerts closer than maxDistance to any of sourceVerts; the two sets may lie on different meshes.
[[nodiscard]] GEOMETRY_API MR::VertBitSet findVertsCloseTo(
    const MR::VertCoords& candidatePoints, const MR::VertBitSet& candidateVerts, const MR::VertCoords& sourcePoints,
    const MR::VertBitSet& sourceVerts, float maxDistance );

// Vertex a picked point of a vertex-snapping widget sits on; invalid when it is not on a vertex.
GEOMETRY_API MR::VertId pickedPointToVert( const MR::PickedPoint& pickedPoint, const MR::Mesh& mesh );
// Vertex of the given faces nearest where the point projects onto them; invalid when none is within maxDistance.
GEOMETRY_API MR::VertId findClosestVertOnFaces(
    const MR::Mesh& mesh, const MR::Vector3f& point, const MR::FaceBitSet& faces, const float maxDistance = FLT_MAX );

GEOMETRY_API MR::Vector3f getMassCenter( const MR::Mesh& mesh, const MR::VertBitSet* vbs );
GEOMETRY_API MR::Vector3f getMassCenter( const MR::Mesh& mesh, const MR::FaceBitSet* fbs );

// Add additional MeshTriPoint to the contour at the end (atTheEnd = true)
// or in the beginning (atTheEnd = false), if they are not on the boundary
GEOMETRY_API MR::MeshTriPoint addBoundaryMeshTriPoint(
    const MR::Mesh& mesh, std::vector<MR::MeshTriPoint>& contour, bool atTheEnd );

GEOMETRY_API bool isClosed(
    const MR::MeshTopology& topology, const std::vector<MR::MeshTriPoint>& trimline, bool suppressLogs = false );
GEOMETRY_API bool isClosed( const MR::MeshTopology& topology, const MR::EdgePath& edgePath );
GEOMETRY_API std::string polylineIsGoodForCutMesh(
    const MR::Mesh& mesh, const std::vector<MR::MeshTriPoint>& trimline );

GEOMETRY_API MR::Mesh cutMeshByClosedTrimLine(
    const MR::Mesh& mesh, const std::vector<MR::MeshTriPoint>& trimline,
    /*out param*/ MR::FaceBitSet* wholeFacesInsideTrimlineOnInputMesh = nullptr );

GEOMETRY_API MR::Mesh splitTrianglesByClosedTrimLine(
    const MR::Mesh& mesh, const std::vector<MR::MeshTriPoint>& trimline,
    /*out param*/ MR::FaceBitSet* exactFacesInsideTrimlineOnOutputMesh = nullptr );

GEOMETRY_API void expandUntil( const MR::MeshTopology& topology, MR::VertBitSet& vbs, size_t atLeastSetNum );
GEOMETRY_API void shrinkUntil( const MR::MeshTopology& topology, MR::VertBitSet& vbs, size_t maxSetNum );
GEOMETRY_API void shrinkUntil( const MR::MeshTopology& topology, MR::FaceBitSet& vbs, size_t maxSetNum );

template <class T>
void expandShrink( const MR::MeshTopology& topology, T& bitset, int hops = 1 )
{
    MR::expand( topology, bitset, hops );
    MR::shrink( topology, bitset, hops );
}

GEOMETRY_API MR::Vector3f getAverageSurfaceNormal( const MR::MeshPart& mp );
GEOMETRY_API MR::Vector3f getAverageSurfaceNormal( const MR::Mesh& mesh, const MR::FaceId f, const int hops );

// false if any valid faces exist
GEOMETRY_API bool isEmpty( const MR::MeshPart& mp );

GEOMETRY_API MR::VertId getTopVertInMeshVertPart( const MR::Vector3f& dir, const MR::MeshVertPart& mp );

GEOMETRY_API MR::VertId getTopVert(
    const MR::Vector3f& dir, const MR::MeshPart& mp,
    const MR::UseAABBTree doUseAABBTree = MR::UseAABBTree::YesIfAlreadyConstructed );

GEOMETRY_API MR::Vector3f getTopPoint(
    const MR::Vector3f& dir, const MR::MeshPart& mp,
    const MR::UseAABBTree doUseAABBTree = MR::UseAABBTree::YesIfAlreadyConstructed );

GEOMETRY_API MR::VertBitSet getVertsAbovePlane( const MR::MeshPart& mp, const MR::Plane3f& plane );
// returns only faces whose three vertices are all above the plane
GEOMETRY_API MR::FaceBitSet getFacesAbovePlane( const MR::MeshPart& mp, const MR::Plane3f& plane );
GEOMETRY_API MR::Mesh getMeshPartAbovePlane( const MR::MeshPart& mp, const MR::Plane3f& plane );

GEOMETRY_API MR::VertBitSet getVertsInsideBoundingBox( const MR::MeshPart& mp, const MR::Box3f& box );
// returns only faces whose three vertices are all inside the box
GEOMETRY_API MR::FaceBitSet getFacesInsideBoundingBox( const MR::MeshPart& mp, const MR::Box3f& box );

GEOMETRY_API MR::Mesh makeCircle(
    const MR::Vector3f& center, const MR::Vector3f& normal, const float radius, const int pointsCount );

// estimate average edge length of all mesh part edges, excluding mesh boundary
GEOMETRY_API float getAverageEdgeLength( const MR::MeshPart& mp );

GEOMETRY_API size_t
getTopIndex( const MR::Vector3f& dir, const std::vector<MR::Vector3f>& line, const MR::BitSet* region = nullptr );

// returns map[new mesh face] = old mesh face
GEOMETRY_API MR::FaceMap associateMeshFaces(
    const MR::Mesh& oldMesh, const MR::Mesh& newMesh, const float maxFacesDistance = 1e-3f );

GEOMETRY_API MR::FaceBitSet findNewFaces( const MR::FaceMap& newToOld, const MR::FaceBitSet& oldFaces );

// Project trimline from old mesh onto newMesh
GEOMETRY_API std::vector<MR::MeshTriPoint> remapMeshTriPoints(
    const std::vector<MR::MeshTriPoint>& trimline, const MR::Mesh& oldMesh, const MR::Mesh& newMesh );

// The faces `hops` triangles away from the mesh boundary, which MR::shrink does not treat as a region boundary.
[[nodiscard]] GEOMETRY_API MR::FaceBitSet shrinkFromBoundary( const MR::MeshTopology& topology, int hops );

struct BoundaryConcaveFacesParams; // forward declaration

// Returns the inner face region of a mesh with boundary faces excluded.
// When concaveParams is nullptr, uses classic shrinkFromBoundary (uniform shrink by hops).
// When concaveParams is provided, uses getBoundaryConcaveFaces to detect and exclude concave boundary faces.
GEOMETRY_API MR::FaceBitSet getMeshBoundaryRegion(
    const MR::Mesh& mesh, const int shrinkHops, const BoundaryConcaveFacesParams* concaveParams = nullptr );

GEOMETRY_API MR::FaceBitSet getLargestPartByArea( const MR::Mesh& mesh, const MR::FaceBitSet& region );

GEOMETRY_API MR::FaceBitSet getFacesWithNormalAlongDir(
    const MR::MeshPart& mp, const MR::Vector3f& dir, const float thresholdDot, const bool doGetLargestComponent );

// From a MeshVertParh, finds a vertex, which projection to the Plane is the closest one to the projection of a ray to
// the same plane (ray's origin and direction define half-space; points from the other half-space are skipped). It is
// believed to be a good alternative to MR::findDirMax for meshes, having flat part, orthogonal to a ray (findDirMax may
// return a vertex far from the line)
GEOMETRY_API MR::VertId findClosestVertToDirectedRayInPlane(
    const MR::Line3f& ray, const MR::MeshVertPart& mp, const MR::Plane3f& plane );

// in ascending order, by size
GEOMETRY_API MR::EdgeLoops getAllRightBoundaries( const MR::MeshPart& mp );
GEOMETRY_API MR::EdgeLoop getLargestRightBoundary( const MR::MeshPart& mp );
GEOMETRY_API MR::EdgeLoops getAllRightBoundariesExceptLargest( const MR::MeshPart& mp );

// if there are some mesh region boundaries, then it is possible to "fill" such holes
// using mesh topology by selecting existing triangles directly "inside" these holes
// Important: you have to control tunnels manually !!
GEOMETRY_API void floodFillHolesInsideRegion(
    const MR::Mesh& mesh, const MR::EdgeLoops& holes, MR::FaceBitSet& region );
GEOMETRY_API void floodFillHolesExceptLargestInsideRegion( const MR::Mesh& mesh, MR::FaceBitSet& region );
GEOMETRY_API void floodFillHolesInsideRegion( const MR::Mesh& mesh, MR::FaceBitSet& region );

// "fill" all except the largest one
GEOMETRY_API void expandShrinkWithIntermediateFloodFillHoles(
    const MR::Mesh& mesh, MR::FaceBitSet& region, const int expand, const int shrink );

using VertAndCoord = std::pair<MR::VertId, float>;
GEOMETRY_API VertAndCoord findMinVertAndCoord( const MR::Mesh& m, const MR::Vector3f& dir );

enum class MeshCenterType
{
    BBox,
    Points,
    Faces
};

GEOMETRY_API MR::Vector3f getMeshPartCenter(
    const MR::MeshPart& mp, const MeshCenterType centerType = MeshCenterType::BBox );

// All parts in positive half-space defined by the plane are kept, others are removed.
GEOMETRY_API MR::Mesh trimWithPlaneEasy(
    const MR::Mesh& mesh, const MR::Plane3f& plane, const float decimateMaxError = FLT_MAX );

// Connects exctly two holes in the mesh with cylinder
GEOMETRY_API bool stitchBorder( MR::Mesh& m, MR::FaceBitSet* outNewFaces = nullptr );

// get boundary faces bitset, i.e. FaceBitSet of faces which locate on a object boundary.
GEOMETRY_API MR::FaceBitSet getFaceOnBoundary( const MR::MeshTopology& topology, const MR::FaceBitSet& region );

} // namespace GeometryUtils
