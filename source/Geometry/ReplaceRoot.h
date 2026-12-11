#pragma once
#include "exports.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRMeshFwd.h"
#include "MRVoxels/MRMoveMeshToVoxelMaxDeriv.h"
#include "MRVoxels/MRVoxelsFwd.h"

#include <optional>

namespace CBCT
{

GEOMETRY_API MR::FaceBitSet calcOutsideLargestPart(
    const MR::Mesh& bone, const MR::Mesh& tooth, const MR::AffineXf3f& xfToothToBone,
    bool hideInitialRootsPenetration );

GEOMETRY_API MR::FaceBitSet checkRootIntersection(
    const MR::Mesh& bone, const MR::Mesh& tooth, const MR::AffineXf3f& xfToothToBone, const MR::FaceBitSet& crownPart,
    float limitDist );

struct ReplaceRootsParam
{
    int relaxInflateIterations = 100;
    int relaxKeepVolumeIterations = 20;
    int aiRootsRelaxInflateIterations = 0; // replaces relaxInflateIterations for roots from AI CBCT segmentation
    int aiRootsRelaxKeepVolumeIterations = 0; // replaces relaxKeepVolumeIterations for roots from AI CBCT segmentation
    float averageEdgeLengthMultiplyCoefficientForSubdivideAndVoxelOperations = 2.f;
    int crownBoundaryVertsExpansionForRelax = 2;
    int crownBoundaryVertsRelaxIteration = 10;
    float crownBoundaryVertsRelaxForce = .5f;
    int stitchVertsExpansionForRelax = 1;
    int stitchVertsRelaxIteration = 10;
    float stitchVertsRelaxForce = .5f;
    int minLibraryMatchVerts = 100; // min crown verts with matching topology required to reset roots from library
    float maxCtToothGapBelowCrown = 3.f; // mm; a CT tooth lying deeper below its crown is not attached
    MLHELPERS_REFLECTED((relaxInflateIterations)(relaxKeepVolumeIterations)(aiRootsRelaxInflateIterations)(aiRootsRelaxKeepVolumeIterations)(averageEdgeLengthMultiplyCoefficientForSubdivideAndVoxelOperations)(crownBoundaryVertsExpansionForRelax)(crownBoundaryVertsRelaxIteration)
        (crownBoundaryVertsRelaxForce)(stitchVertsExpansionForRelax)(stitchVertsRelaxIteration)(stitchVertsRelaxForce)(minLibraryMatchVerts)(maxCtToothGapBelowCrown))
};

struct ReplaceRootData
{
    const MR::Mesh& toothMesh;
    const MR::FaceBitSet& toothCrownFaces;
    const MR::Vector3f& occlusalDirection;
    const MR::Mesh& ctTooth;
    const int fdi = 0;
    ReplaceRootsParam params;

    // Params for voxel surfacing
    MR::MoveMeshToVoxelMaxDerivSettings moveMeshToVoxelMaxDerivSettings;
    MR::VdbVolume const* vdbVolume = nullptr;
    MR::AffineXf3f worldXfTooth;
    MR::AffineXf3f worldXfvoxels;
};

GEOMETRY_API std::optional<MR::Mesh> replaceRoot( const ReplaceRootData& );

} // namespace CBCT
