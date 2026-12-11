#include "IButtonsWidget.h"

#include "SceneListWidget.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"

#include "MRViewer/MRRibbonConstants.h"

namespace
{

// unscaled, between tab and panel, and between closed tab and edge of screen
constexpr float cToggleTabGapUnscaled = 8.f;

} // namespace

float IButtonsWidget::borderUnscaled_() const
{
    return SI::UI::styleFloatUnscaled( style_, "FrameBorderSize" );
}

void IButtonsWidget::addButton( const IButtonsWidget::ButtonData& buttonData )
{
    const MR::Vector2i& buttonPos = buttonData.position;
    buttonsFrame_ = {
        { std::min( buttonsFrame_.min.x, buttonPos.x ), std::min( buttonsFrame_.min.y, buttonPos.y ) },
        { std::max( buttonsFrame_.max.x, buttonPos.x + 1 ), std::max( buttonsFrame_.max.y, buttonPos.y + 1 ) } };

    buttons_.push_back( buttonData );
}

void IButtonsWidget::clearButtons()
{
    buttons_.clear();
    buttonsFrame_ = cDefaultButtonFrame_;
}

ImVec2 IButtonsWidget::calculateWidgetPosition_() const
{
    const MenuProperties menuProperties = getMenuProperties();
    const float menuScale = MR::UI::scale();

    auto getWidgetPositionIfNoParentExists = [&]() -> ImVec2
    {
        ImVec2 pos = ImVec2{ menuProperties.leftMenuWidth / menuScale, menuProperties.ribbonHeight };

        if ( params_.positionOffset.x >= 0 )
            pos.x += params_.positionOffset.x;
        else
            pos.x = ImGui::GetMainViewport()->Size.x / menuScale - getWidth() - std::abs( params_.positionOffset.x );
        if ( params_.positionOffset.y >= 0 )
            pos.y += params_.positionOffset.y;
        else
            pos.y = ImGui::GetMainViewport()->Size.y / menuScale - getHeight() - std::abs( params_.positionOffset.y );
        return pos;
    };

    ImVec2 widgetPosition;
    if ( parent_ )
    {
        // get parent's actual current window position from ImGui (fresh, not stale)
        // this handles cases where viewport position changed (minimize/restore, monitor move)
        // Note: Parent has to be drawn before the child in the same frame
        ImGuiWindow* parentWindow = ImGui::FindWindowByName( parent_->getName().c_str() );
        if ( !parentWindow ) // weird
        {
            Logs::error( "Parent widget {} exists but no window.", parent_->getName() );
            return getWidgetPositionIfNoParentExists();
        }

        const ImVec2 parentScreenPos = parentWindow->Pos;
        const ImVec2 mainViewportPos = ImGui::GetMainViewport()->Pos;
        const ImVec2 parentViewportRelative = parentScreenPos - mainViewportPos;
        widgetPosition = parentViewportRelative / menuScale;

        if ( parent_->getParams().positionOffset.x >= 0 )
        {
            widgetPosition.x += parent_->getWidth();
            widgetPosition.x += std::abs( params_.positionOffset.x );
        }
        else
        {
            widgetPosition.x -= getWidth();
            widgetPosition.x -= std::abs( params_.positionOffset.x );
        }
        if ( params_.positionOffset.y > 0.f )
            widgetPosition.y += params_.positionOffset.y;
    }
    else
    {
        widgetPosition = getWidgetPositionIfNoParentExists();
    }

    return widgetPosition;
}

void IButtonsWidget::drawRibbonButton_( const ButtonData& button ) const
{
    if ( auto ribbonMenu = MR::Viewer::instance()->getMenuPluginAs<MR::RibbonMenu>() )
    {
        const ImVec2 buttonSize = params_.buttonSize * MR::UI::scale();

        MR::DrawButtonParams params{
            MR::DrawButtonParams::SizeType::Small, buttonSize, MR::cMiddleIconSize,
            MR::DrawButtonParams::RootType::Toolbar };

        const auto& buttonDrawer = ribbonMenu->getRibbonButtonDrawer();
        buttonDrawer.drawButtonItem( button.menuItemInfo, params );
    }
}

void IButtonsWidget::makeCollapsible()
{
    collapsible_.emplace();
}

bool IButtonsWidget::isOpen()
{
    return !collapsible_ || !HelpersUI::panelToggleTabsShown() || collapsible_->isOpen();
}

void IButtonsWidget::drawToggleTab()
{
    if ( !collapsible_ || !HelpersUI::panelToggleTabsShown() || buttons_.empty() ||
         buttonsFrame_ == cDefaultButtonFrame_ )
        return;

    const float menuScale = MR::UI::scale();
    const bool open = collapsible_->isOpen();
    const bool atLeft = params_.positionOffset.x >= 0;
    const SI::UI::PanelEdge edge = atLeft ? SI::UI::PanelEdge::Left : SI::UI::PanelEdge::Right;
    const float halfTab = SI::UI::panelToggleTabSize( edge ).x * 0.5f;
    const float gap = cToggleTabGapUnscaled * menuScale;

    const ImVec2 widgetPos = calculateWidgetPosition_() * menuScale;
    const ImVec2 widgetSize{ getWidth() * menuScale, getHeight() * menuScale };
    // where the panel stands off from: the edge of what the menu leaves to the scene
    const float offsetX = std::abs( params_.positionOffset.x ) * menuScale;

    float centerX = 0.f;
    if ( atLeft )
        centerX = open ? widgetPos.x + widgetSize.x + gap + halfTab : widgetPos.x - offsetX + gap + halfTab;
    else
        centerX = open ? widgetPos.x - gap - halfTab : widgetPos.x + widgetSize.x + offsetX - gap - halfTab;
    // on the height of the panel, open or not, so the tab does not jump
    const ImVec2 center{ centerX, widgetPos.y + widgetSize.y * 0.5f };

    if ( SI::UI::panelToggleTab( ( name_ + "ToggleTab" ).c_str(), edge, open, center ) )
        collapsible_->setOpen( !open );
}
