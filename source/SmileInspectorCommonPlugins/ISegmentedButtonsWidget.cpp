#include "ISegmentedButtonsWidget.h"

#include "CollapsingButtonsWidget.h"
#include "DeveloperModePlugin.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIStyleGuards.h"

void ISegmentedButtonsWidget::drawButton_( const ButtonData& button ) const
{
    const MR::Vector2i buttonPos{ button.position.x - buttonsFrame_.min.x, button.position.y - buttonsFrame_.min.y };
    const ImVec2 cursorPos = ImVec2{
        ( borderUnscaled_() + params_.padding.x + buttonPos.x * ( params_.buttonSize.x + params_.spacing.x ) ),
        ( borderUnscaled_() + params_.padding.y + buttonPos.y * ( params_.buttonSize.y + params_.spacing.y ) ) };

    ImGui::SetCursorPos( cursorPos * MR::UI::scale() );

    drawRibbonButton_( button );
}

void ISegmentedButtonsWidget::draw()
{
    if ( buttons_.empty() || buttonsFrame_ == cDefaultButtonFrame_ )
        return;

    const float menuScale = MR::UI::scale();
    ImVec2 widgetPosition = calculateWidgetPosition_(); // unscaled
    widgetPosition *= menuScale;
    MR::ImGuiMV::SetNextWindowPosMainViewport( widgetPosition, ImGuiCond_Always );

    const ImVec2 windowSize{ getWidth() * menuScale, getHeight() * menuScale };
    ImGui::SetNextWindowSize( windowSize );

    // the ground of the widget, its corners and its outline, all of them the style's and already scaled
    const HelpersUI::WithStyle widgetStyle( style_ );

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoSavedSettings;
    ImGui::Begin( name_.c_str(), nullptr, flags );

    MR::UI::TestEngine::pushTree( "ISegmentedButtonsWidget" + name_ );
    for ( const auto& button : buttons_ )
    {
        drawButton_( button );
    }

    MR::UI::TestEngine::popTree();
    ImGui::End();
}

float ISegmentedButtonsWidget::getHeight() const
{
    if ( buttons_.empty() || buttonsFrame_ == cDefaultButtonFrame_ )
        return 0.f;

    const int rowsCount = buttonsFrame_.size().y;
    const float heightUnscaled = rowsCount * params_.buttonSize.y + ( rowsCount - 1 ) * params_.spacing.y +
        2.f * params_.padding.y + 2.f * borderUnscaled_();
    return heightUnscaled;
}

float ISegmentedButtonsWidget::getWidth() const
{
    if ( buttons_.empty() || buttonsFrame_ == cDefaultButtonFrame_ )
        return 0.f;

    const int columnsCount = buttonsFrame_.size().x;
    const float widthUnscaled = columnsCount * params_.buttonSize.x + ( columnsCount - 1 ) * params_.spacing.x +
        2.f * params_.padding.x + 2.f * borderUnscaled_();
    return widthUnscaled;
}
