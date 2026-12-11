#pragma once

#include "exports.h"

#include "MRMesh/MRVector3.h"

namespace AnalyticalCurves
{

// s(t) = at3 + bt2 + ct + d;
// s(0) = x1, s'(0) = tan1, s(1) = x2, s'(1) = tan2
//   s(0) = d = x1
//   s'(0) = c = tan1
//   s(1) = a + b + c + d = x2
//   s'(1) = 3a + 2b + c = tan2
//     3a + 3b = 3x2 - 3x1 - 3tan1
//     3a + 2b = tan2 - tan1
//       b = 3x2 - 3x1 - 2tan1 - tan2

GEOMETRY_API MR::Vector3f cubicCurveAt(
    const MR::Vector3f& x1, const MR::Vector3f& tan1, const MR::Vector3f& x2, const MR::Vector3f& tan2, const float t );

} // namespace AnalyticalCurves
