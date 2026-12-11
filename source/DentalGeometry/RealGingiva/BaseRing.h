#pragma once
#include "../exports.h"

#include "DataModel/BaseRingLayout.h"
#include "DataModel/DentalContainer.h"

#include "MRMesh/MRAffineXf3.h"

#include <vector>

namespace RealGingiva
{

// The layout's ring, one point per slice, around the teeth moved from zeroStageToothXfs to toothXfs; empty on failure.
[[nodiscard]] DENTALGEOMETRY_API std::vector<MR::Vector3f> layOutBaseRing(
    const DataModel::BaseRingLayout& layout, const DentalContainer<MR::AffineXf3f>& zeroStageToothXfs,
    const DentalContainer<MR::AffineXf3f>& toothXfs );

} // namespace RealGingiva
