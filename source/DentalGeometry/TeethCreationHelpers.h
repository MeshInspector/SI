#pragma once
#include "exports.h"

#include "DataModel/JawPair.h"
#include "DataModel/Tooth.h"

namespace DentalUtils
{
// try to setup first approximation of tooth localBasis (occlusial and buccal directions).
// Use Jaw occlusial direction as occlusion and direction from jaw center to tooth bounding box center as buccal.
// If force is false, setup direction in case of it not setup only.
DENTALGEOMETRY_API void setupDefaultToothBasis(
    std::shared_ptr<DataModel::JawPair> jp, std::shared_ptr<DataModel::Tooth> t, bool force = false );

} // namespace DentalUtils
