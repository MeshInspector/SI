#include "Interpolation.h"

#include "MRMesh/MRMatrix4.h"

namespace GeometryUtils
{

float linearInterpolationByTwoPoints( const float x, const float x1, const float x2, const float fx1, const float fx2 )
{
    assert( x1 < x2 );
    const float dx = x2 - x1;
    if ( dx == 0.0f )
    {
        return ( fx1 + fx2 ) * 0.5f;
    }
    return fx1 + ( x - x1 ) * ( fx2 - fx1 ) / dx;
}

// interpolation of y = f(x) in point x
// x0 < x1 < x2 < x3
float cubicInterpolationByFourPoints(
    const float x, const float x0, const float x1, const float x2, const float x3, const float fx0, const float fx1,
    const float fx2, const float fx3 )
{
    assert( x0 < x1 && x1 < x2 && x2 < x3 );
    const float xNorm = x - x0, x1Norm = x1 - x0, x2Norm = x2 - x0, x3Norm = x3 - x0;

    const MR::Matrix4<float> A(
        { { 0.0f, 0.0f, 0.0f, 1.0f },
          { x1Norm * x1Norm * x1Norm, x1Norm * x1Norm, x1Norm, 1.0f },
          { x2Norm * x2Norm * x2Norm, x2Norm * x2Norm, x2Norm, 1.0f },
          { x3Norm * x3Norm * x3Norm, x3Norm * x3Norm, x3Norm, 1.0f } } );

    const MR::Vector4<float> B( fx0, fx1, fx2, fx3 );

    const MR::Matrix4<float> A_inv = A.inverse();

    if ( A_inv == MR::Matrix4<float>() )
    {
        return linearInterpolationByTwoPoints( x, x1, x2, fx1, fx2 );
    }

    const MR::Vector4<float> C = A_inv * B;

    return C.x * xNorm * xNorm * xNorm + C.y * xNorm * xNorm + C.z * xNorm + C.w;
};

float findCubicInterpolatedValue( const float x, const std::map<float, float>& data )
{
    if ( data.empty() )
        return 0.0f;

    const auto upper = data.lower_bound( x );
    if ( upper == data.end() )
        return data.rbegin()->second;
    if ( upper == data.begin() )
        return upper->second;

    const auto lower = std::prev( upper );

    const float x1 = lower->first;
    const float y1 = lower->second;
    const float x2 = upper->first;
    const float y2 = upper->second;

    if ( std::distance( data.begin(), lower ) < 1 || std::distance( upper, data.end() ) < 2 )
    {
        return linearInterpolationByTwoPoints( x, x1, x2, y1, y2 );
    }

    const auto lower2 = std::prev( lower );
    const auto upper2 = std::next( upper );

    const float x0 = lower2->first;
    const float y0 = lower2->second;
    const float x3 = upper2->first;
    const float y3 = upper2->second;

    return cubicInterpolationByFourPoints( x, x0, x1, x2, x3, y0, y1, y2, y3 );
}

} // namespace GeometryUtils
