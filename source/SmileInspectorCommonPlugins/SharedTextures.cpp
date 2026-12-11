#include "SharedTextures.h"

#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIUtils.h"

namespace HelpersUI
{

std::shared_ptr<MR::ImGuiImage> getLeftMouseButtonTexture( const MR::Vector2f& sizeScaled )
{
    // cached by file, size and colour, as the cross below
    return ImGuiHelpers::loadIconSVG(
        SI::UI::cMouseLeftIcon, { std::round( sizeScaled.x ), std::round( sizeScaled.y ) }, MR::Color::black() );
}

std::shared_ptr<MR::ImGuiImage> getCrossTexture( const MR::Vector2f& sizeScaled )
{
    // loadIconSVG keeps what it rasterized, by file and size, so asking every frame costs a lookup, and
    // a size that changed - a screen of another scale - rasterizes anew instead of stretching the old one
    return ImGuiHelpers::loadIconSVG(
        SI::UI::cDeleteContourIcon, { std::round( sizeScaled.x ), std::round( sizeScaled.y ) } );
}

} // namespace HelpersUI
