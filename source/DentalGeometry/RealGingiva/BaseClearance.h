#pragma once
#include "../exports.h"

#include "DataModel/RealGingivaParams.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRPlane3.h"

namespace RealGingiva
{

// Vertices that had gone under the base plane, the deepest of them in mm, and what the lift left.
struct BaseClearanceStats
{
    int sunkVertCount = 0;
    float deepestBelowBase = 0.f;
    int remainingVertCount = 0; // still under it after the relax, so lifted once more
    int turnedFaceCount = 0; // faces round the lifted ones the lift and its relax turned over
};

// Lifts what sank over half the clearance under the base plane above it, faded out and relaxed; `sharpVerts` unrelaxed.
DENTALGEOMETRY_API BaseClearanceStats keepAboveBase(
    const MR::MeshTopology& topology, const MR::VertCoords& zeroStagePoints, const MR::Plane3f& basePlane,
    const MR::VertBitSet& movableVerts, const MR::VertBitSet& sharpVerts,
    const DataModel::DeformerParams::BaseClearance& params, MR::VertCoords& points );

} // namespace RealGingiva
