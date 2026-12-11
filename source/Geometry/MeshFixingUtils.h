#pragma once
#include "exports.h"

#include "MRMesh/MRMesh.h"

namespace MeshFixingUtils
{

// Compute self-intersections (i.e. colliding triangles) on a *mp* as FaceBitSet
GEOMETRY_API MR::FaceBitSet findSelfIntersections( const MR::MeshPart& mp );

// Remove *faces* (it is supposed that faces == self intersections), expanded by *hops* triangles,
// and fill created holes
GEOMETRY_API MR::FaceBitSet selfInterSectionsRemoveAndFill(
    MR::Mesh& mesh, const MR::FaceBitSet& faces, const int hops );

// Try to heal FaceBitSet of a mesh repeating selfInterSectionsRemoveAndFill *steps* times and removing
// colliding faces, expanded by *hops* triangles. Return amount of self-colliding triangles after finish
GEOMETRY_API size_t healFaces( MR::Mesh& mesh, MR::FaceBitSet& faces, const int hops, const int steps );

// If a mesh has more than 1 component, remove all of them except the largest one (by area).
// Return an amount of deleted faces
GEOMETRY_API size_t removeComponentsExceptLargest( MR::Mesh& mesh );

// true, if at least one component removed
GEOMETRY_API bool removeSmallComponentsByArea( MR::Mesh& mesh, const float minAvailableArea );
// true, if at least one component removed
GEOMETRY_API bool removeSmallComponentsByArea(
    const MR::Mesh& mesh, MR::FaceBitSet& region, const float minAvailableArea );

// Clean whole mesh; remove tunnels and self intersections, fill holes, subdivide filled regions.
// This function changes topology and apply pack. Recommended as initial clean only
// A last hole is left open only if its box diagonal exceeds half the scan's, as the open bottom of a scan.
GEOMETRY_API void initialClean(
    MR::Mesh& gumMesh, size_t selfIntersectionFixIterations, const float maxTunnelLength,
    const size_t expandTunnelAreaHops, size_t fixTunnelsIterations );

GEOMETRY_API std::shared_ptr<MR::FaceBitSet> fillHoleComplexWithAvgEdgeSize( MR::Mesh& m, MR::EdgeId e );
//  Fill all holes in the mesh using complex metrics and subdivide filled region down to precalculated average edge
//  length Can exclude largest hole depending on exceptLargest input directive returns vector of newarly created faces
//  per each filled hole
GEOMETRY_API std::vector<MR::FaceBitSet> fillAllHolesComplexWithAvgEdgeSize( MR::Mesh& mesh, bool exceptLargest );

// Reduce mesh detalization by decimating triangles down to targetTrianglesNumber triangles number
GEOMETRY_API bool decimate(
    MR::Mesh& mesh, int targetTrianglesNumber, float maxTriangleAspectRatio = 5.f, MR::FaceBitSet* region = nullptr,
    const MR::ProgressCallback& progressCallback = nullptr );

// Checks if the normals of a (en)closed (no holes or boundaries) object are inverted. Returns true if mesh inverted.
GEOMETRY_API MR::Expected<bool> isClosedMeshInverted( MR::Mesh& mesh );

// Fix tunnels fill holes except Largest (if exceptLargest = true)
GEOMETRY_API std::vector<MR::FaceBitSet> fixTunnels(
    MR::Mesh& m, float maxTunnelLength, size_t expandTunnelAreaHops, bool exceptLargest );

} // namespace MeshFixingUtils
