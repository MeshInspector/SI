#pragma once

template <typename T>
T mmToMeters( T deg )
{}

template <>
[[nodiscard]] inline float mmToMeters( float mm )
{
    return mm / 1000.0f;
}

template <>
[[nodiscard]] inline double mmToMeters( double mm )
{
    return mm / 1000.0;
}

template <typename T>
T mmToCm( T deg )
{}

template <>
[[nodiscard]] inline float mmToCm( float mm )
{
    return mm / 10.0f;
}

template <>
[[nodiscard]] inline double mmToCm( double mm )
{
    return mm / 10.0;
}

template <typename T>
T mmToMicrons( T deg )
{}

template <>
[[nodiscard]] inline float mmToMicrons( float mm )
{
    return mm * 1000.0f;
}

template <>
[[nodiscard]] inline double mmToMicrons( double mm )
{
    return mm * 1000.0;
}

template <typename T>
T micronsToMm( T deg )
{}

template <>
[[nodiscard]] inline float micronsToMm( float mm )
{
    return mm / 1000.0f;
}

template <>
[[nodiscard]] inline double micronsToMm( double mm )
{
    return mm / 1000.0;
}

template <typename T>
struct LengthTypeT
{
    T value = T( 0 ); // in mm
    LengthTypeT() = default;
    LengthTypeT( T val ) : value( val ) {}
    operator T() const noexcept { return value; }

    [[nodiscard]] constexpr T meters() const { return mmToMeters<T>( value ); }
    [[nodiscard]] constexpr T mm() const { return value; }
    [[nodiscard]] constexpr T cm() const { return mmToCm<T>( value ); }
    [[nodiscard]] constexpr T microns() const { return mmToMicrons<T>( value ); }
};

using LengthType = LengthTypeT<float>;
using LengthTypeeD = LengthTypeT<double>;

template <typename T>
inline void adl_fromSerializableFormat( std::nullptr_t, LengthTypeT<T>& lengthType, T val )
{
    lengthType = val;
}

template <typename T>
inline T adl_toSerializableFormat( std::nullptr_t, LengthTypeT<T> lengthType )
{
    return lengthType.mm();
}
