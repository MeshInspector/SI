#pragma once
#include "exports.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRMeshFwd.h"

#include <optional>

namespace Geometry
{

enum class BasisType
{
    World,
    Parent,
    Local
};

// Checks if a transformation (xf , AffineXf3f ) is trivial
GEOMETRY_API bool isTrivialTransformation( const MR::AffineXf3f& xf );

// in case of mesh now in a world coordinates (means have trivial worldXf)
// return original shared_ptr, else transform mesh to world basis and return it
GEOMETRY_API const std::shared_ptr<MR::Mesh>& getWorldBasisMeshTransform( MR::ObjectMesh* obj );

// in case of mesh now in a parent coordinates (means have trivial xf)
// return original shared_ptr, else transform mesh to parent basis and return it
GEOMETRY_API const std::shared_ptr<MR::Mesh>& getParentBasisMeshTransform( MR::ObjectMesh* obj );

// Based on basisType return `mesh()`, `getParentBasisMeshTransform()` , or `getWorldBasisMeshTransform()`
GEOMETRY_API const std::shared_ptr<MR::Mesh>& getMeshInBasisTransform( MR::ObjectMesh* obj, BasisType basisType );

enum class laplacianAttractionType
{
    FullMesh,
    Boundary
};

// Attraction targetMesh to referenceMesh
// project vertsOnReferenceForAttraction of referenceMesh  from  onto   projectedRegionOnTarget region  of  targetMesh
// for find best vert in target Mesh and then project back to projectedRegionOnReference region of referenceMesh  for
// laplacian each "sampling" vert will be used
GEOMETRY_API void ApplyLaplacianAttraction(
    const MR::Mesh& referenceMesh, MR::Mesh& targetMesh, const MR::VertBitSet& vertsOnReferenceForAttraction,
    const MR::VertBitSet& affectedVert, int sampling,
    MR::FaceBitSet* projectedRegionOnreference = (MR::FaceBitSet*)nullptr,
    MR::FaceBitSet* projectedRegionOntarget = (MR::FaceBitSet*)nullptr );

// if fullCrown apply Laplacian for full crown, over vice only for boundary
GEOMETRY_API void laplacianAttraction(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::VertBitSet& affectedVert,
    int shrinkFromBoundaryHops, int sampling, BasisType basisType, laplacianAttractionType type );

// Same as above, but accepts a pre-computed face region on the reference mesh
// instead of computing shrinkFromBoundary internaly.
GEOMETRY_API void laplacianAttraction(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::VertBitSet& affectedVert,
    const MR::FaceBitSet& referenceFaceRegion, int sampling, BasisType basisType, laplacianAttractionType type );

// Perform laplacian attraction point of target mesh, which located close to reference mesh boundary
// Originally used for attract some points of tooth mesh to crown mesh boundary into MatchTeeth procedure
GEOMETRY_API void laplacianAttractionBoundary(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::VertBitSet& affectedVert,
    int shrinkFromBoundaryHops, int sampling, BasisType basisType );

// Same as above, but accepts a pre-computed face region on the reference mesh.
GEOMETRY_API void laplacianAttractionBoundary(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::VertBitSet& affectedVert,
    const MR::FaceBitSet& referenceFaceRegion, int sampling, BasisType basisType );

// Perform laplacian attraction point of target mesh to the full reference.
// Originally used for attract tooth mesh to crown mesh into MatchTeeth procedure
GEOMETRY_API void laplacianAttractionFullMesh(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::VertBitSet& affectedVert,
    int shrinkFromBoundaryHops, int sampling, BasisType basisType );

// Same as above, but accepts a pre-computed face region on the reference mesh.
GEOMETRY_API void laplacianAttractionFullMesh(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::VertBitSet& affectedVert,
    const MR::FaceBitSet& referenceFaceRegion, int sampling, BasisType basisType );

// Perform laplacian attraction of  The most distant point of the target mesh in a given direction to the most distant
// point of the reference mesh in the same given direction.
// Originally used for attract top occlusial point of tooth mesh to top occlusial point of crown mesh into MatchTeeth
// procedure directly after `Fit` i.e. registration method. It is need due to the peculiarity of the registration
// procedure, which can shift the cutting (incisal)  edge of the anterior teeth significantly up or down if the
// thickness of the tooth and crown differ. The effect is especially noticeable on the incisors, where the cutting
// (incisal) edge is very small in area
GEOMETRY_API void laplacianAttractionTopPoint(
    MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::Vector3f& worldDirestion, BasisType basisType );

/*
// special function for cut or expand root
GEOMETRY_API void rootPointMove(
const MR::ObjectMesh* tScan, MR::ObjectMesh* tLibrary, float maxDist, MR::Vector3f upDirection, float shiftValue,
std::optional<MR::VertId> rootPoint );
*/

using BoundedPoint = std::optional<MR::PointOnFace>;
using BoundedPoints = std::vector<BoundedPoint>;

// Finds connected regions on two meshes using the projection of points from one object onto the other. Commonly used in
// many tooth matching methods to connect a deformable tooth and a crown.
GEOMETRY_API BoundedPoints
getMeshBoundedPointProjectPoint( const MR::Mesh& meshFrom, const MR::Mesh& meshTo, const float maxDistance );

// A softer way to find connected regions on two meshes using ray tracing, by casting a ray along the surface from one
// object and intersecting the ray with another. Commonly used in many tooth matching methods to connect a deformed
// tooth and a crown.
GEOMETRY_API BoundedPoints
getMeshBoundedPointIntersectRay( const MR::Mesh& meshFrom, const MR::Mesh& meshTo, const float maxDistance );

struct BoundedPointsResults
{
    MR::VertBitSet boundedVerts;
    float averageDistance = 0.0f;
    MLHELPERS_REFLECTED((boundedVerts)(averageDistance))
};

// return a VertBitSet of bounded point finded using getMeshBoundedPointProjectPoint or getMeshBoundedPointIntersectRay.
// Made some additional statistical calculations. Optionally return a vector of bounded points into pointer `points
GEOMETRY_API BoundedPointsResults getMeshBoundedPointsVertBitSet(
    const MR::Mesh& mestTo, const MR::Mesh& meshFrom, const float maxDistance, const bool useIntersectRay,
    std::vector<std::pair<MR::Vector3f, MR::Vector3f>>* points = nullptr );

// Call this before invoking `tbb::parallel_for` or any other TBB parallel algorithms whenever spatial operations on
// a mesh, such as `mesh.projectPoint` or `mesh.signedDistance`, are performed. MeshLib optimizations can cause the
// computation of the AABB tree within `tbb::parallel_for` to spawn numerous TBB tasks, potentially leading to a
// stack overflow.
void meshAABBTreeForceRecalculate( auto&&... mesh )
{
    ( static_cast<void>( mesh.getAABBTree() ), ... );
}

struct ProjectPointObjectTransformationParams
{
    int shrinkFromBoundaryHops = 2;
    float maxDistance = 1.0f;
    bool useIntersectRayForProjecton = false;
    int unprojectedPointsRelaxHops = 10;

    // When true, uses getBoundaryConcaveFaces instead of shrinkFromBoundary for boundary detection.
    bool useBoundaryConcaveFaces = false;

    MLHELPERS_REFLECTED((shrinkFromBoundaryHops)(maxDistance)(useIntersectRayForProjecton)(unprojectedPointsRelaxHops)(useBoundaryConcaveFaces))
};

// The algorithm projects points of one mesh onto another. This is usually used to project tooth points onto the crown.
// Therefore, we will further call the reference a scan and the target a tooth. The greatest difficulty here is
// processing the boundary,  when many points of the tooth that should formally already be in the root or in the IP
// region are projected directly onto the crown boundary.Forming various folds.We make two types of projection, one
// through `ProjectPoint`, and the other through `IntersectRay`. `IntersectRay` is used to check that the tooth normal
// at the projected point is directed so that the ray fired from the point hits the crown, and not past it. If
// this ray hits the crown( at the required distance ), then we project this point, otherwise we relax the point many
// times.This approach allows us to avoid most of the problems with projection onto the crown boundary.
GEOMETRY_API bool projectPointObjectTransformationWithIntersectRayControll(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const ProjectPointObjectTransformationParams& par,
    BasisType basisType );

// Same as above, but accepts a pre-computed face region on the reference mesh
// instead of computing shrinkFromBoundary internaly.
GEOMETRY_API bool projectPointObjectTransformationWithIntersectRayControll(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const ProjectPointObjectTransformationParams& par,
    BasisType basisType, const MR::FaceBitSet& referenceFaceRegion );

struct MeshIntersectionResult
{
    float minDist;
    MR::VertId deepestPoint;
    MR::VertBitSet crossingRegion;

    MLHELPERS_REFLECTED( 
        (minDist )
        (deepestPoint )
        (crossingRegion ) 
    )
};

// calculate signed distance per each Vert into meshFrom mesh
GEOMETRY_API std::vector<std::optional<float>> perVertSignedDistances(
    const MR::Mesh& meshFrom, const MR::Mesh& meshTo, const float maxDistance = std::numeric_limits<float>::max(),
    const MR::VertBitSet* regionFromVertBitSet = nullptr );

// return a minimal distance between mesh, and fill two MeshIntersectionResult struct for detect object intersections.
GEOMETRY_API float findTwoObjectsIntersections(
    const MR::ObjectMesh* object1, const MR::ObjectMesh* object2, MeshIntersectionResult& intersection1with2,
    MeshIntersectionResult& intersection2with1, const MR::VertBitSet& regionObj1, const MR::VertBitSet& regionObj2 );

// project point to mesh and then analyze triangle and get closest Vert to the projection point
// in case of no valid project return std::nullopt
GEOMETRY_API std::optional<MR::VertId> getBestVertexCorrespondingToPoint(
    const MR::Mesh& targetMesh, const MR::Vector3f& point,
    const MR::FaceBitSet* projectedRegion = (MR::FaceBitSet*)nullptr );

// get boundary vertices  bitset, i.e. VertBitSet of vets which locate on a object boundary.
GEOMETRY_API MR::VertBitSet getVertexOnBoundary(
    const MR::MeshTopology& topology, const MR::FaceBitSet& regionForShrink );

// Returns affine transform that scales geometry only along the given axis.
// center is a fixed point of the transform.
// axisDir does not need to be normalized.
// scale > 1 stretches along the axis.
// 0 < scale < 1 compresses along the axis.
// scale < 0 mirrors along the axis and scales.
GEOMETRY_API MR::AffineXf3f rescaleMeshOneDimension(
    const MR::Mesh& mesh, const MR::Vector3f& center, const MR::Vector3f& axisDir, float scale );

GEOMETRY_API float getMeshPartSizeAlongAxis( const MR::MeshPart& mp, const MR::Vector3f& axisDir );

} // namespace Geometry
