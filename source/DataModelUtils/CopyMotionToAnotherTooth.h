#pragma once
#include "exports.h"

namespace DataModelUtils
{

// if objFrom is not tooth or objTo is not tooth do nothing
DATAMODELUTILS_API void copyMotionToAnotherObject(
    const std::shared_ptr<MR::Object>& objFrom, const std::shared_ptr<MR::Object>& objTo, const MR::AffineXf3f& addXf );

} // namespace DataModelUtils
