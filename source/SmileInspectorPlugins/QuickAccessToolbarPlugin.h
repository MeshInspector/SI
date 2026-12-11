#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/UpdateRibbonMenu.h"

#include "MRViewer/MRViewerPlugin.h"

#include <functional>
#include <optional>

namespace MR
{
class RibbonMenu;
class RibbonMenuItem;
struct MenuItemInfo;
} // namespace MR

// Quick access panel under the ribbon, centred: the items of the toolbar, Active Jaw with the icon of the
// choice, and the button that customizes the list
class QuickAccessToolbarPlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    QuickAccessToolbarPlugin();
    virtual ~QuickAccessToolbarPlugin() noexcept;

    SMILEINSPECTORPLUGINS_API static QuickAccessToolbarPlugin* instance();

    using PressItem = std::function<void( const std::shared_ptr<MR::RibbonMenuItem>& )>;
    // Item drawn by hand is pressed through menu, which alone may press it: menu passes how
    SMILEINSPECTORPLUGINS_API void setPressItem( PressItem pressItem );
private:
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;
    virtual void preDraw_() override;

    // Draws panel unless closed, and says where its tab goes
    void drawToolbar_( MR::RibbonMenu& ribbonMenu );
    // The Active Jaw button of the toolbar, its icon showing the choice
    void drawActiveJawButton_( const MR::MenuItemInfo& info, const ImVec2& itemSize ) const;
    // The arrow beside the compass button, which opens its settings under that button, standing at @p buttonMin
    void drawCompassArrow_( const MR::MenuItemInfo& info, const ImVec2& itemSize, const ImVec2& buttonMin );
    // The settings the arrow opened, out of the style of the panel
    void drawCompassSettings_();

    PressItem pressItem_;
    HelpersUI::InterfaceDefaultChoice open_;
    // tab of this frame: none when panel has no room or nothing to show
    std::optional<ImVec2> tabCenter_;
    // where the compass settings open this frame, in the main viewport: none when the panel shows no arrow
    std::optional<ImVec2> compassSettingsPos_;
    // open until the arrow closes them or the compass is turned off: a click in the scene works with them open
    bool compassSettingsOpen_ = false;
    // where the user dragged them, in the main viewport, for the session; none while they stand under the button
    std::optional<ImVec2> compassSettingsMovedPos_;
};
