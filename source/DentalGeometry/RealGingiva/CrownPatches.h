#pragma once
#include "../exports.h"

#include "DataModel/DentalContainer.h"
#include "DataModel/RealGingivaParams.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRMeshMetrics.h"
#include "MRMesh/MRVector3.h"

#include <vector>

namespace RealGingiva
{

using DataModel::UnderToothFillMetric;
using DataModel::UnderToothParams;
using DataModel::UnderToothSmoothing;

// The live vertices of each tooth's ring as a point cloud: the cleanup deletes some, and their points stay behind.
[[nodiscard]] DENTALGEOMETRY_API std::vector<MR::PointCloud> makeRingClouds(
    const MR::Mesh& mesh, const std::vector<ToothID>& teeth, const DentalContainer<MR::VertBitSet>& marginVerts );

// FLT_MAX for a ring the cleanup deleted whole.
[[nodiscard]] DENTALGEOMETRY_API float distanceSqToRing( const MR::PointCloud& ringCloud, const MR::Vector3f& point );

// The holes of the mesh, each a loop with the hole on its left, that run through none of the given vertices.
[[nodiscard]] DENTALGEOMETRY_API std::vector<MR::EdgeLoop> findHolesClearOf(
    const MR::MeshTopology& topology, const MR::VertBitSet& avoidedVerts );

// What the drop behind the terminal teeth left on the edge of the scan.
struct ScanOpening
{
    MR::VertBitSet verts; // of the dropped faces, still on the scan
    MR::VertBitSet cutRimVerts; // those of `verts` on the scan's rim or its own holes, where no crown ring runs
};

// The holes of the mesh but those along an `opening` without crown rings: two of its vertices in a row, or the rim.
[[nodiscard]] DENTALGEOMETRY_API std::vector<MR::EdgeLoop> findHolesOffTheOpening(
    const MR::MeshTopology& topology, const ScanOpening& opening );

// The metric a hole is triangulated by; `holeEdge` is any edge of the hole.
[[nodiscard]] DENTALGEOMETRY_API MR::FillHoleMetric makeFillMetric(
    const MR::Mesh& mesh, MR::EdgeId holeEdge, UnderToothFillMetric metric );

// A membrane pulled tight over the region, if asked for, then relaxed.
DENTALGEOMETRY_API void smoothRegion(
    MR::Mesh& mesh, const MR::VertBitSet& region, bool harmonic, int relaxIterations );
DENTALGEOMETRY_API void smoothRegion(
    const MR::MeshTopology& topology, MR::VertCoords& points, const MR::VertBitSet& region, bool harmonic,
    int relaxIterations );
// A membrane pulled tight over the region: the harmonic surface its rim, held still, spans.
DENTALGEOMETRY_API void pullMembrane(
    const MR::MeshTopology& topology, MR::VertCoords& points, const MR::VertBitSet& region );

// The faces under all the teeth together.
[[nodiscard]] DENTALGEOMETRY_API MR::FaceBitSet unionOfPatches( const DentalContainer<MR::FaceBitSet>& underTooth );

// Whether a face, by its dirDblArea before and now, turned past acos( minTurnCos ); one too small before is not judged.
[[nodiscard]] DENTALGEOMETRY_API bool isFaceTurned(
    const MR::Vector3f& dirDblAreaBefore, const MR::Vector3f& dirDblArea, float minTurnCos = 0.f,
    float minJudgedDoubleArea = 0.f );

// Closes each hole made of crown rings, but those along the `opening` without them, and splits it between its teeth.
[[nodiscard]] DENTALGEOMETRY_API MR::Expected<DentalContainer<MR::FaceBitSet>> fillCrownHoles(
    MR::Mesh& mesh, const DentalContainer<MR::VertBitSet>& marginVerts, const ScanOpening& opening,
    const MR::VertBitSet& saddleVerts, const UnderToothParams& params );

// Closes the holes of the scan that run through none of the cutting line's points.
DENTALGEOMETRY_API void fillHolesOffTheCut(
    MR::Mesh& mesh, const std::vector<MR::VertId>& trimlineKeyVerts, const UnderToothParams& params );

} // namespace RealGingiva
