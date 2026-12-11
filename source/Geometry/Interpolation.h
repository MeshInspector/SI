#pragma once

#include "exports.h"

#include <map>

namespace GeometryUtils
{

// interpolation of y = f(x) in point x
// x1 < x2
GEOMETRY_API float linearInterpolationByTwoPoints(
    const float x, const float x1, const float x2, const float fx1, const float fx2 );

// interpolation of y = f(x) in point x
// x0 < x1 < x2 < x3
GEOMETRY_API float cubicInterpolationByFourPoints(
    const float x, const float x0, const float x1, const float x2, const float x3, const float fx0, const float fx1,
    const float fx2, const float fx3 );

GEOMETRY_API float findCubicInterpolatedValue( const float x, const std::map<float, float>& data );

} // namespace GeometryUtils
