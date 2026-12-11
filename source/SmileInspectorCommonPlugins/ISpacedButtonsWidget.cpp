#include "ISpacedButtonsWidget.h"

#include "DeveloperModePlugin.h"
#include "SIUIElements.h"

#include "MRViewer/MRRibbonConstants.h"

void ISpacedButtonsWidget::drawButton_( const ButtonData& button ) const
{
    drawRibbonButton_( button );
}

void ISpacedButtonsWidget::draw()
{
    if ( buttons_.empty() || buttonsFrame_ == cDefaultButtonFrame_ )
        return;

    const float menuScale = MR::UI::scale();
    ImVec2 widgetPosition = calculateWidgetPosition_(); // unscaled
    widgetPosition *= menuScale;
    MR::ImGuiMV::SetNextWindowPosMainViewport( widgetPosition, ImGuiCond_Always );

    const ImVec2 windowSize{ getWidth() * menuScale, getHeight() * menuScale };
    ImGui::SetNextWindowSize( windowSize );

    const ImVec2 padding = params_.padding * menuScale;
    const ImVec2 buttonSize = params_.buttonSize * menuScale;
    const ImVec2 spacing = params_.spacing * menuScale;

    // The plate of every button, its corners and its outline are the style's; the widget measures itself
    // with the last two, so they are read rather than pushed. The window keeps no border of its own:
    // with one the buttons would be cut off at the sides.
    const float rounding = SI::UI::styleFloat( style_, "FrameRounding" );
    const float border = SI::UI::styleFloat( style_, "FrameBorderSize" );

    ImGui::PushStyleVar( ImGuiStyleVar_WindowRounding, rounding );
    ImGui::PushStyleVar( ImGuiStyleVar_WindowBorderSize, 0 );

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground;
    ImGui::Begin( name_.c_str(), nullptr, flags );

    MR::UI::TestEngine::pushTree( "ISpacedButtonsWidget" + name_ );

    // EK: we have to get actual window position now, otherwise consider ImGui::GetMainViewport()->WorkPos
    const ImVec2 actualWidgetPosition = ImGui::GetWindowPos();

    for ( const auto& button : buttons_ )
    {
        const MR::Vector2i buttonPos{
            button.position.x - buttonsFrame_.min.x, button.position.y - buttonsFrame_.min.y };

        const ImVec2 rectSize{ buttonSize.x + 2 * padding.x + 2 * border, buttonSize.y + 2 * padding.y + 2 * border };

        const ImVec2 rectMin = actualWidgetPosition +
            ImVec2{ buttonPos.x * ( rectSize.x + spacing.x ), buttonPos.y * ( rectSize.y + spacing.y ) };

        const ImVec2 rectMax = rectMin + rectSize;

        // draw rounded opaque background for button only
        const auto plate = SI::UI::styleColor( style_, ImGuiCol_FrameBg ).getUInt32();
        const auto outline = SI::UI::styleColor( style_, ImGuiCol_Border ).getUInt32();
        ImGui::GetWindowDrawList()->AddRectFilled( rectMin, rectMax, plate, rounding );
        ImGui::GetWindowDrawList()->AddRect( rectMin, rectMax, outline, rounding, 0, border );

        ImGui::SetCursorScreenPos( rectMin + padding + ImVec2{ border, border } );
        drawButton_( button );
    }

    MR::UI::TestEngine::popTree();
    ImGui::End();
    ImGui::PopStyleVar( 2 );
}

float ISpacedButtonsWidget::getHeight() const
{
    if ( buttons_.empty() || buttonsFrame_ == cDefaultButtonFrame_ )
        return 0.f;

    const int rowsCount = buttonsFrame_.size().y;
    const float heightUnscaled =
        rowsCount * ( params_.buttonSize.y + 2.f * params_.padding.y + 2.f * borderUnscaled_() ) +
        float( rowsCount - 1 ) * params_.spacing.y;
    return heightUnscaled;
}

float ISpacedButtonsWidget::getWidth() const
{
    if ( buttons_.empty() || buttonsFrame_ == cDefaultButtonFrame_ )
        return 0.f;

    const int columnsCount = buttonsFrame_.size().x;
    const float widthUnscaled =
        columnsCount * ( params_.buttonSize.x + 2.f * params_.padding.x + 2.f * borderUnscaled_() ) +
        float( columnsCount - 1 ) * params_.spacing.x;
    return widthUnscaled;
}
