#pragma once
#include "../exports.h"

#include "DataModel/RealGingivaParams.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRId.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector3.h"

#include <vector>

namespace RealGingiva
{

// A tooth mesh in its own coordinates and what places it where the zero stage has it.
struct PlacedTooth
{
    const MR::Mesh* mesh = nullptr;
    MR::AffineXf3f xf;
};

using DataModel::SaddleParams;

// The points between `from` and `to`, both left out.
struct Saddle
{
    std::vector<MR::Vector3f> points;
    float sag = 0.f;
    // the least distance its middle half keeps from the two teeth
    float clearance = 0.f;
};

// The bridge between two papilla tips, points `spacing` apart: midway between the teeth, hung below the contact.
[[nodiscard]] DENTALGEOMETRY_API Saddle layOutSaddle(
    const MR::Vector3f& from, const MR::Vector3f& to, const PlacedTooth& firstTooth, const PlacedTooth& secondTooth,
    const MR::Vector3f& occlusalDir, const SaddleParams& params, float spacing );

// Whether the path from `from` through `points` to `to` crosses the mesh anywhere but at its two ends.
[[nodiscard]] DENTALGEOMETRY_API bool bridgePassesThroughScan(
    const MR::Mesh& mesh, MR::VertId from, MR::VertId to, const std::vector<MR::Vector3f>& points );

} // namespace RealGingiva
