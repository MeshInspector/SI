#pragma once

#include "exports.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector3.h"

namespace DentalGeneration
{

/// General information about the tooth (shape, location, orientation)
struct ToothData
{
    /// tooth surface
    std::shared_ptr<const MR::Mesh> mesh;
    /// transformation from tooth basis (axes and center) space in mesh space
    /// basis X = left-right
    /// basis Y = inside-outside
    /// basis Z = root-crown
    /// basis 0 = center
    MR::AffineXf3f basis;
    /// transform from tooth space into world space
    MR::AffineXf3f xf;
};

/// Filler creation parameters
struct FillerParams
{
    /// general (jaw) upward direction
    MR::Vector3f occlusalDir = MR::Vector3f::plusZ();
    /// progress callback
    MR::ProgressCallback progress;
};

} // namespace DentalGeneration
