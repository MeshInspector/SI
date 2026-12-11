#include "ColorUtils.h"

#include <cassert>

namespace Utils
{
namespace Color
{

MR::Color getInterpolatedColor( const MR::Color& c0, const MR::Color& c1, float t )
{
    assert( 0.f <= t && t <= 1.f );
    t = std::clamp( t, 0.f, 1.f );
    const int r = static_cast<int>( std::round( std::clamp( c0.r + t * ( c1.r - c0.r ), 0.f, 255.f ) ) );
    const int g = static_cast<int>( std::round( std::clamp( c0.g + t * ( c1.g - c0.g ), 0.f, 255.f ) ) );
    const int b = static_cast<int>( std::round( std::clamp( c0.b + t * ( c1.b - c0.b ), 0.f, 255.f ) ) );
    return { r, g, b };
}

MR::Color getColorWithChangedAlpha( const MR::Color& c, const float alpha )
{
    return { c.r, c.g, c.b, int( 255 * std::clamp( alpha, 0.f, 1.f ) ) };
}

} // namespace Color
} // namespace Utils
