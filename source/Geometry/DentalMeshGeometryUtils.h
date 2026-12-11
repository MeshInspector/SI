#pragma once
#include "exports.h"

#include "MRMesh/MRFaceFace.h"

namespace MR
{
struct Mesh;
}

namespace DentalGeometryUtils
{

GEOMETRY_API MR::Vector3f findMostBuccalToothPoint(
    const MR::Mesh& toothMesh, const MR::FaceBitSet& crownPart, const MR::Vector3f& occlusal,
    const MR::Vector3f& buccal );

} // namespace DentalGeometryUtils
