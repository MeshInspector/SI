#pragma once

#include "exports.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMesh.h"

#include <optional>

namespace PartialOffsetHealing
{

struct Params
{
    float voxelSize = 0.05f; // mm, of the grid the cover over a problem region is built in
    float offset = 0.1f; // mm the cover stands off the faces it swallows; at least voxelSize
    int expandHops = 2; // the problem faces are widened by this many rings before they are covered
    int maxExpandHops = 16; // a cover that does not unite is tried again twice as wide, up to this many rings
    int settleHops = 2; // rings of the mesh round a united cover decimated and relaxed with it; 0 - no settling
    int settleRounds = 5; // rounds of relaxing the settled region, each kept only while no new self-intersection comes
    int settleRelaxIterations = 10; // relax iterations of one round

    bool operator==( const Params& ) const = default;

    MLHELPERS_REFLECTED(
        ( voxelSize )( offset )( expandHops )( maxExpandHops )( settleHops )( settleRounds )( settleRelaxIterations ) )
};

struct Healed
{
    MR::Mesh mesh;
    MR::FaceMap newToOldFaces; // every face of `mesh` to the input face it came from or lies over
    MR::VertMap oldToNewVerts; // the input vertices left out of the covers; a swallowed one maps to nothing
    MR::FaceBitSet coverFaces; // the faces of `mesh` the covers gave
    int coveredRegionCount = 0;
    int nearKeptRegionCount = 0; // reaching `keptVerts` or the mesh boundary
    bool nearKeptCut = false; // those were cut back out of the cover's reach and covered; else left as they were
    int expandHops = 0; // the widening the covers united at
    bool settleDecimated = false; // the region round the covers decimated; undone when it made self-intersections
    int settledRounds = 0; // relax rounds kept
};

// The mesh united with a voxel cover over the widened `problemFaces`, kept off `keptVerts` and the boundary.
[[nodiscard]] GEOMETRY_API MR::Expected<Healed> healByPartialOffset(
    const MR::Mesh& mesh, const MR::FaceBitSet& problemFaces, const Params& params,
    const MR::VertBitSet* keptVerts = nullptr );

// The self-intersections of `region` (whole mesh if null) healed so; nullopt when there are none.
[[nodiscard]] GEOMETRY_API MR::Expected<std::optional<Healed>> healSelfIntersections(
    const MR::Mesh& mesh, const Params& params, const MR::VertBitSet* keptVerts = nullptr,
    const MR::FaceBitSet* region = nullptr );

// Each valid face of `mesh` that `newToOldFaces` leaves unmapped given the face of `original` its centre projects onto.
GEOMETRY_API void mapUnmappedFacesByProjection(
    const MR::Mesh& mesh, const MR::MeshPart& original, MR::FaceMap& newToOldFaces );

// The faces of the healed mesh that came from or lie over `oldFaces` of the input.
[[nodiscard]] GEOMETRY_API MR::FaceBitSet mapToHealedFaces(
    const MR::FaceBitSet& oldFaces, const MR::FaceMap& newToOldFaces );

} // namespace PartialOffsetHealing
