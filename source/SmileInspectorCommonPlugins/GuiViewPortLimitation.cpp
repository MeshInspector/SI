#include "GuiViewPortLimitation.h"

namespace HelpersUI
{

LimitImGuiToViewport::LimitImGuiToViewport( const MR::Viewport& viewport )
  : LimitImGuiToViewport( viewport, { ImGui::GetBackgroundDrawList(), ImGui::GetForegroundDrawList() } )
{}

LimitImGuiToViewport::LimitImGuiToViewport( const MR::Viewport& viewport, std::vector<ImDrawList*> drawLists_ )
  : viewport_( &viewport ), drawLists_( std::move( drawLists_ ) )
{
    [[maybe_unused]] bool r = lock();
    assert( r );
}

LimitImGuiToViewport::~LimitImGuiToViewport()
{
    (void)unlock();
}

bool LimitImGuiToViewport::lock()
{
    if ( locked_ )
        return false;

    auto [a, b] = getViewportRect( *viewport_ );

    for ( ImDrawList* list : drawLists_ )
    {
        list->PushClipRect( a, b, true );
    }

    locked_ = true;
    return true;
}

bool LimitImGuiToViewport::unlock()
{
    if ( locked_ )
    {
        for ( ImDrawList* list : drawLists_ )
            list->PopClipRect();
        locked_ = false;
        return true;
    }
    return false;
}

ViewportRect getViewportRect( const MR::Viewport& viewport )
{
    ViewportRect ret;

    const ImGuiViewport* mainVp = ImGui::GetMainViewport();
    const auto& rect = viewport.getViewportRect();

    const float x0 = mainVp->WorkPos.x + rect.min.x;
    const float x1 = mainVp->WorkPos.x + rect.max.x;

    const float y0 = mainVp->WorkPos.y + ( mainVp->WorkSize.y - rect.max.y );
    const float y1 = mainVp->WorkPos.y + ( mainVp->WorkSize.y - rect.min.y );

    ret.leftUpperCorner = { x0, y0 };
    ret.rightLowerCorner = { x1, y1 };

    return ret;
}

} // namespace HelpersUI
