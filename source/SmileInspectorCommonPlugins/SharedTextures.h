#pragma once
#include "exports.h"

#include <memory>
namespace MR
{
class ImGuiImage;
}

namespace HelpersUI
{

// The left mouse button of a hint, black, rasterized to the size it is asked for in scaled pixels
COREPLUGINS_API std::shared_ptr<MR::ImGuiImage> getLeftMouseButtonTexture( const MR::Vector2f& sizeScaled );
// The cross that deletes what it stands on - a segment, an attachment. An svg rasterized to the size it
// is asked for, in scaled pixels, so a caller drawing it at its own size gets it crisp at that size.
COREPLUGINS_API std::shared_ptr<MR::ImGuiImage> getCrossTexture( const MR::Vector2f& sizeScaled );
} // namespace HelpersUI
