#pragma once

#include "Geometry/exports.h"

#include "MRMesh/MRColor.h"

namespace Geometry::MLSegmentation
{

constexpr int kClassCount = 16; // green shades = tooth arch positions per jaw
constexpr int kGumClass = 0; // gum / background (black)
constexpr int kWhiteClass = kClassCount + 1; // label outside the palette (white)

GEOMETRY_API MR::Color classColor( int cls );

GEOMETRY_API int classByColor( MR::Color color );

} // namespace Geometry::MLSegmentation
