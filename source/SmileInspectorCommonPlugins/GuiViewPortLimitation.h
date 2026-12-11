#pragma once
#include "exports.h"

namespace HelpersUI
{
class LimitImGuiToViewport
{
private:
    const MR::Viewport* viewport_ = nullptr;
    std::vector<ImDrawList*> drawLists_;
    bool locked_ = false;
public:
    LimitImGuiToViewport( const LimitImGuiToViewport& ) = delete;
    LimitImGuiToViewport& operator=( const LimitImGuiToViewport& ) = delete;

    // Applies to `ImGui::Get{Back,Fore}groundDrawList()` by default.
    [[nodiscard]] LimitImGuiToViewport( const MR::Viewport& viewport );

    [[nodiscard]] LimitImGuiToViewport( const MR::Viewport& viewport, std::vector<ImDrawList*> drawLists_ );

    ~LimitImGuiToViewport();

    [[nodiscard]] bool lock();
    [[nodiscard]] bool unlock();
};

struct ViewportRect
{
    ImVec2 leftUpperCorner;
    ImVec2 rightLowerCorner;
};

[[nodiscard]] ViewportRect getViewportRect( const MR::Viewport& viewport );

} // namespace HelpersUI
