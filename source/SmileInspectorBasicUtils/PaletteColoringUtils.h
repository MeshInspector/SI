#pragma once
#include "exports.h"

#include <memory>

namespace MR
{
class Palette;
struct Color;
} // namespace MR

namespace PaletteColoringUtils
{
BASICUTILS_API std::shared_ptr<MR::Palette> initPalette(
    const MR::Color& lowValueColor, const MR::Color& topValueColor, float limit, const int discretizationLevel = 10 );
}
