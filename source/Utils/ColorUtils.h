#pragma once
#include "exports.h"

#include "MRMesh/MRColor.h"

namespace Utils
{
namespace Color
{

UTILS_API MR::Color getInterpolatedColor( const MR::Color& c0, const MR::Color& c1, float t );

// alpha in [0.f, 1.f]
UTILS_API MR::Color getColorWithChangedAlpha( const MR::Color& color, const float alpha );

} // namespace Color
} // namespace Utils
