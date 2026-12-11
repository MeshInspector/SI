#pragma once

#include "exports.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector3.h"

#include <utility>
#include <vector>

namespace Geometry
{

struct DividedTrimLineOutput
{
    std::pair<std::vector<MR::Vector3f>, std::vector<MR::Vector3f>> points;
    std::pair<MR::BitSet, MR::BitSet> verts;
};

/// splits a closed trim line into its buccal (first) and lingual (second) parts
GEOMETRY_API DividedTrimLineOutput extractDividedTrimLine(
    const std::vector<MR::Vector3f>& trimline, const MR::Vector3f& occlusal, const MR::Vector3f& facial );

/// splits the only boundary of the mesh into its buccal (first) and lingual (second) vertices
GEOMETRY_API std::pair<MR::VertBitSet, MR::VertBitSet> extractDividedBoundary(
    const MR::Mesh& mesh, MR::Vector3f occlusal, MR::Vector3f facial );

} // namespace Geometry
