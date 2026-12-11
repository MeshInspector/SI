#pragma once
#include "../exports.h"

#include "MarginRings.h"

#include "DataModel/RealGingivaMarkup.h"

// What the deformers that solve for the surface between the margin rings share: the vertices a solve is set up from,
// and the rings put where the teeth carry them.
namespace RealGingiva
{

struct SurfaceSolveVerts
{
    MR::VertBitSet deformableVerts;
    MR::VertBitSet ringVerts;
    MR::VertBitSet distalAnchors;
};

// What a solve moves: down the wall if the cut follows the teeth, else the scan alone, its rim held if unanchored.
struct SurfaceSolveRegion
{
    MR::VertBitSet freeVerts;
    bool throughWall = false;
};

// What a surface solve over the zero stage is set up from: its vertices, what it moves and the topology it runs on.
struct SurfaceSolveSetup
{
    SurfaceSolveVerts verts;
    SurfaceSolveRegion region;
    MR::MeshTopology topology;
};

// The vertices, the region and the topology of a surface solve over the zero stage.
[[nodiscard]] DENTALGEOMETRY_API SurfaceSolveSetup setUpSurfaceSolve(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
    const std::vector<MarginRing>& rings, float distalAnchorOffset, bool cutLineFollowsTeeth );

// The topology the solve runs on: without the base, and without the wall unless the solve goes through it.
[[nodiscard]] DENTALGEOMETRY_API MR::MeshTopology makeSurfaceSolveTopology(
    const MR::MeshTopology& zeroStageTopology, const DataModel::RealGingivaMarkup& markup, bool throughWall );

// `freeVerts` without the pieces of `topology` nothing outside them holds, which would leave a solve singular.
[[nodiscard]] DENTALGEOMETRY_API MR::VertBitSet dropUnheldPieces(
    const MR::MeshTopology& topology, const MR::VertBitSet& freeVerts );

// Puts the vertices of every moving ring where its tooth carries them.
DENTALGEOMETRY_API void placeMovingRings(
    const std::vector<RingMotion>& motions, const MR::VertCoords& zeroStagePoints, MR::VertCoords& points );

} // namespace RealGingiva
