#pragma once

#include "exports.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRVoxels/MRWeightedPointsShell.h"

namespace DentalGeneration
{

/// Parameters for aligner generation
struct GenerateAlignerParams
{
    // size of the voxel for voxelisation
    float voxelSize = 0.2f;

    // initial offset from the surface in order to close small gaps between the teeth
    float initialOffset = 1.5f;

    // thickness of the moving part of the aligner
    float baseThickness = 0.75f;

    // the distance between resulting aligner and initial mesh
    float offsetFromMesh = 0.02f;

    // additional thickness for each part of the mesh
    std::vector<MR::WeightedShell::ParametersRegions::Region> regions;

    /// interpolation distance between the weights of the regions
    /// determines the sharpness of transitions between different regions
    float interpolationDist = 0;

    // progress callback
    MR::ProgressCallback cb = {};
};

/// Generates aligner
/// @param mesh Must be a closed surface containing teeth and gingiva.
/// @param polyline Cutting line, corresponding to the @p mesh. Must have a single closed contour without self
/// intersections.
/// @param params Generation parameters
[[nodiscard]] DENTALGEOMETRY_API MR::Expected<MR::Mesh> generateAligner(
    const MR::Mesh& mesh, const MR::Polyline3& polyline, GenerateAlignerParams params );

} // namespace DentalGeneration
