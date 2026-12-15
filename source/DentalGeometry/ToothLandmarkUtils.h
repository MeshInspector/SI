#pragma once
#include "exports.h"

namespace ToothLandmarkUtils
{

DENTALGEOMETRY_API std::pair<MR::Vector3f, MR::Vector3f> calculateMipAndDipLandmarks(
    const std::shared_ptr<DataModel::Tooth> tooth, const std::shared_ptr<DataModel::Crown> crown = nullptr );

// no need in getting the entire tooth as an argument
DENTALGEOMETRY_API MR::Vector3f calculateCmpLandmark( const MR::Vector3f& mip, const MR::Vector3f& dip );

DENTALGEOMETRY_API MR::Vector3f calculateMbcLandmark(
    const std::shared_ptr<DataModel::Tooth> tooth, const std::shared_ptr<DataModel::Crown> crown = nullptr );

} // namespace ToothLandmarkUtils
