#pragma once

#include "MRMesh/MRConstants.h"

template <typename T>
T degToRad( T deg )
{}

template <>
[[nodiscard]] inline float degToRad( float deg )
{
    return deg * MR::PI_F / 180.0f;
}

template <>
[[nodiscard]] inline double degToRad( double deg )
{
    return deg * MR::PI / 180.0;
}

template <typename T>
T radToDeg( T deg )
{}

template <>
[[nodiscard]] inline float radToDeg( float rad )
{
    return rad * 180.f / MR::PI_F;
}

template <>
[[nodiscard]] inline double radToDeg( double rad )
{
    return rad * 180.0 / MR::PI;
}

template <typename T>
struct AngleTypeT
{
    T value = T( 0 ); // in radians
    AngleTypeT() = default;
    AngleTypeT( T val ) : value( val ) {}
    operator T() const noexcept { return value; }

    [[nodiscard]] constexpr T degrees() const { return radToDeg<T>( value ); }
    [[nodiscard]] constexpr T radians() const { return value; }
};

using AngleType = AngleTypeT<float>;
using AngleTypeD = AngleTypeT<double>;

template <typename T>
inline void adl_fromSerializableFormat( std::nullptr_t, AngleTypeT<T>& angle, T val )
{
    angle.value = degToRad<T>( val );
}

template <typename T>
inline T adl_toSerializableFormat( std::nullptr_t, AngleTypeT<T> angle )
{
    return angle.degrees();
}
