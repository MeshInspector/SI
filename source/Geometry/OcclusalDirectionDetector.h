#pragma once
#include "exports.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRPlane3.h"

namespace Geometry
{
namespace OcclusalDirectionDetector
{

struct ThicknessOutput
{
    MR::VertScalars meshThickness;
    MR::VertBitSet verts;
    MR::Plane3f plane;
    MR::Vector3f facial;
    MR::Vector3f center;
    float thicknessLimit = 6.f; // out
    operator bool() const noexcept { return verts.count(); }
};

GEOMETRY_API ThicknessOutput detectByThickness( const MR::Mesh& m, float thicknessLimit = 6.f );
GEOMETRY_API std::array<MR::MeshTriPoint, 3> detectThreePointsByThickness(
    const MR::Mesh& m, float thicknessLimit = 6.f );
} // namespace OcclusalDirectionDetector
} // namespace Geometry
