#include "CubicCurve.h"

#include "Utils/Logs.h"

#include "MRMesh/MRVector3.h"

namespace AnalyticalCurves
{

MR::Vector3f cubicCurveAt(
    const MR::Vector3f& x1, const MR::Vector3f& tan1, const MR::Vector3f& x2, const MR::Vector3f& tan2, const float t )
{
    if ( t < 0 || t > 1 )
    {
        assert( false );
        Logs::error( "Spline: t out of bounds {}", t );
        return {};
    }

    const MR::Vector3f& c = tan1;
    const MR::Vector3f& d = x1;
    const MR::Vector3f b = 3.f * x2 - 3.f * x1 - 2.f * tan1 - tan2;
    const MR::Vector3f a = x2 - d - c - b;

    return a * t * t * t + b * t * t + c * t + d;
}

} // namespace AnalyticalCurves
