#pragma once
#include "exports.h"

#include "MRMesh/MRMeshFwd.h"

#include <cmath>
#include <limits>

namespace Utils
{
namespace Float
{

template <typename T>
inline bool isFinite( const T& value )
    requires std::is_floating_point_v<T>
{
    return std::isfinite( value );
}

template <typename T>
inline bool isFinite( const MR::Vector2<T>& value )
{
    return isFinite( value.x ) && isFinite( value.y );
}

template <typename T>
inline bool isFinite( const MR::Vector3<T>& value )
{
    return isFinite( value.x ) && isFinite( value.y ) && isFinite( value.z );
}

template <typename T>
inline bool isFinite( const MR::Vector4<T>& value )
{
    return isFinite( value.x ) && isFinite( value.y ) && isFinite( value.z ) && isFinite( value.w );
}

template <typename T>
inline bool isFinite( const MR::Quaternion<T>& value )
{
    return isFinite( value.a ) && isFinite( value.b ) && isFinite( value.c ) && isFinite( value.d );
}

template <typename T>
inline bool isFinite( const MR::Matrix2<T>& value )
{
    return isFinite( value.x ) && isFinite( value.y );
}

template <typename T>
inline bool isFinite( const MR::Matrix3<T>& value )
{
    return isFinite( value.x ) && isFinite( value.y ) && isFinite( value.z );
}

template <typename T>
inline bool isFinite( const MR::AffineXf<MR::Vector2<T>>& value )
{
    return isFinite( value.A ) && isFinite( value.b );
}

template <typename T>
inline bool isFinite( const MR::AffineXf<MR::Vector3<T>>& value )
{
    return isFinite( value.A ) && isFinite( value.b );
}

inline float roundWithPrecision( float dist, const int precision )
{
    const float unitFactor = std::pow( 10.f, static_cast<float>( precision ) );
    return std::round( dist * unitFactor ) / unitFactor;
};

inline bool isSameFloat( float a, float b )
{
    constexpr float eps = 10.f * std::numeric_limits<float>::epsilon();
    return std::abs( a - b ) < eps;
}

} // namespace Float
} // namespace Utils
