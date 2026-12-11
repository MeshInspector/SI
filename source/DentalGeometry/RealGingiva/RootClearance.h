#pragma once
#include "../exports.h"

#include "DataModel/IGingivaDeformer.h"
#include "DataModel/RealGingivaParams.h"

#include "MRMesh/MRBitSet.h"

namespace RealGingiva
{

struct RootClearanceParams
{
    float minClearance = 0.f;
    float marginTaper = 0.f;
    float spreadRadius = 0.f;
    int iterations = 0;
    bool keepZeroStageShortfall = true; // a vertex the zero stage had closer is only kept from getting closer
};

// Vertices short of their clearance before the first push and after the last one, and the worst shortfall in mm.
struct RootClearanceStats
{
    int intrudedVertCount = 0;
    int remainingVertCount = 0;
    float worstMissingBefore = 0.f;
    float worstMissingAfter = 0.f;
};

// Pushes the moved gingiva back out of the roots the teeth carried into it, spreading each push over the surface
// around. `marginDistances` taper the clearance near the crown margins, `sharpVerts` are kept out of the smoothing.
DENTALGEOMETRY_API RootClearanceStats keepClearOfRoots(
    const DataModel::GingivaDeformerInput& input, const MR::MeshTopology& topology, const MR::VertBitSet& movableVerts,
    const MR::VertBitSet& sharpVerts, const MR::VertScalars& marginDistances, const RootClearanceParams& params,
    MR::VertCoords& points );

// Pushes `movableVerts` of a mesh standing where the teeth are off their roots, as keepClearOfRoots does.
DENTALGEOMETRY_API RootClearanceStats keepClearOfStillTeeth(
    MR::Mesh& mesh, const MR::VertBitSet& movableVerts, const DentalContainer<const MR::Mesh*>& toothMeshes,
    const DentalContainer<MR::AffineXf3f>& toothXfs, const MR::VertScalars& marginDistances,
    const RootClearanceParams& params );

// Pushes the zero stage's wall off the roots in full, split finer where it is pushed; wallFaces gains the new faces.
DENTALGEOMETRY_API RootClearanceStats keepWallClearOfRoots(
    MR::Mesh& mesh, MR::FaceBitSet& wallFaces, const DentalContainer<const MR::Mesh*>& toothMeshes,
    const DentalContainer<MR::AffineXf3f>& toothXfs, const DataModel::WallRootClearanceParams& params );

} // namespace RealGingiva
