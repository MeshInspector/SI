#pragma once
#include "exports.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRPointCloud.h"

#include <cstddef>
#include <vector>

namespace PointCloudUtils
{

GEOMETRY_API MR::PointCloud makePointCloudFromPts( const std::vector<MR::Vector3f>& pts );

GEOMETRY_API MR::Expected<std::vector<size_t>> farthestPointSampleDeterministic(
    const std::vector<MR::Vector3f>& pts, const size_t numSamples );

} // namespace PointCloudUtils
