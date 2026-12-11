#include "SIUIElements.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"

#include "Utils/FatalErrors.h"

namespace
{

// Unscaled, per design: across the edge and along it, and the chevron in the middle
constexpr float cTabThicknessUnscaled = 28.f;
constexpr float cTabLengthUnscaled = 56.f;
constexpr float cChevronSizeUnscaled = 16.f;

const char* sChevron( const SI::UI::PanelEdge edge, const bool open )
{
    using SI::UI::PanelEdge;
    switch ( edge )
    {
    case PanelEdge::Left:
        return open ? SI::UI::cChevronLeftIcon : SI::UI::cChevronRightIcon;
    case PanelEdge::Right:
        return open ? SI::UI::cChevronRightIcon : SI::UI::cChevronLeftIcon;
    case PanelEdge::Top:
        return open ? SI::UI::cChevronUpIcon : SI::UI::cChevronDownIcon;
    }
    MLHelpers::fatalError( "Unknown panel edge" );
}

} // namespace

namespace SI::UI
{

ImVec2 panelToggleTabSize( const PanelEdge edge )
{
    const float scale = MR::UI::scale();
    const float thickness = std::round( cTabThicknessUnscaled * scale );
    const float length = std::round( cTabLengthUnscaled * scale );
    return edge == PanelEdge::Top ? ImVec2( length, thickness ) : ImVec2( thickness, length );
}

bool panelToggleTab( const char* id, const PanelEdge edge, const bool open, const ImVec2& center )
{
    const ImVec2 size = panelToggleTabSize( edge );
    // whole pixels: chevron is rasterized at its size and would blur on fractional position
    MR::ImGuiMV::SetNextWindowPosMainViewport(
        ImVec2( std::round( center.x - size.x * 0.5f ), std::round( center.y - size.y * 0.5f ) ), ImGuiCond_Always );
    ImGui::SetNextWindowSize( size );

    ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 0.f, 0.f ) );
    ImGui::PushStyleVar( ImGuiStyleVar_WindowBorderSize, 0.f );
    ImGui::PushStyleVar( ImGuiStyleVar_WindowMinSize, ImVec2( 0.f, 0.f ) );

    // NoBringToFrontOnFocus: created in layer of its panel, below splash and sign-in that cover whole window -
    // tab appears after them, and new window would otherwise go on top
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoBringToFrontOnFocus;
    // the tab stands beside a panel on purpose, dialogs need not keep clear of it
    const std::string windowName = std::string( id ) + "[rect_allocator_ignore]";

    bool pressed = false;
    if ( ImGui::Begin( windowName.c_str(), nullptr, flags ) )
    {
        HelpersUI::WithStyle style( SI::UI::cPanelToggleTabStyle );
        const float chevron = std::round( cChevronSizeUnscaled * MR::UI::scale() );
        pressed = ImGuiHelpers::buttonIconicSvg( sChevron( edge, open ), { chevron, chevron }, id, { size.x, size.y } );
    }
    ImGui::End();
    ImGui::PopStyleVar( 3 );
    return pressed;
}

} // namespace SI::UI
