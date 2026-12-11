#include "QuickAccessToolbarPlugin.h"

#include "SmileInspectorCommonPlugins/ActiveJaw.h"
#include "SmileInspectorCommonPlugins/ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"

#include "DataModelUtils/i18n.h"

#include "Utils/Utf8Stuff.h"

#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonFontManager.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRToolbar.h"
#include "MRViewer/MRUITestEngine.h"

namespace
{

QuickAccessToolbarPlugin* sInstance{ nullptr };

#define QUICK_ACCESS_TOOLBAR_STYLE_GUARD HelpersUI::WithStyle qaToolbarStyleGuard( "QuickAccessToolbar" );
#define QUICK_ACCESS_TOOLBAR_SETTINGS_BUTTON_STYLE_GUARD \
    HelpersUI::WithStyle qaSettingsButtonStyleGuard( "QuickAccessCustomize" );
#define QUICK_ACCESS_TOOLBAR_DISABLED_BUTTON_STYLE_GUARD \
    HelpersUI::WithStyle qaDisabledButtonStyleGuard( "QuickAccessToolbarButtonDisabled" );
#define QUICK_ACCESS_TOOLBAR_TEXT_STYLE_GUARD HelpersUI::WithStyle qaTextStyleGuard( "QuickAccessSettingsText" );

// the divider between two groups of the bar; drawn by hand, so the style is read and not pushed
constexpr char cToolbarSeparatorStyle[] = "QuickAccessToolbarSeparator";

// unscaled, between panel and tab under it
constexpr float cToggleTabGapUnscaled = 8.f;

constexpr char cCompassItemName[] = "Experimental Compass plugin";
constexpr char cCompassArrowIcon[] = "double_arrow_down.svg";
// the width of the design, unscaled
// the arrow stands in the panel without the outline its buttons have
constexpr char cCompassArrowStyle[] = "QuickAccessCompassArrow";
constexpr float cCompassSettingsWidth = 340.f;

// the arrow is drawn only where the plugin it opens is there
bool sHasCompassArrow( const std::string& item )
{
    return item == cCompassItemName && ExperimentalCompassPlugin::instance();
}

} // namespace

QuickAccessToolbarPlugin::QuickAccessToolbarPlugin()
{
    sInstance = this;
}

QuickAccessToolbarPlugin::~QuickAccessToolbarPlugin() noexcept
{
    sInstance = nullptr;
}

QuickAccessToolbarPlugin* QuickAccessToolbarPlugin::instance()
{
    return sInstance;
}

void QuickAccessToolbarPlugin::setPressItem( PressItem pressItem )
{
    pressItem_ = std::move( pressItem );
}

void QuickAccessToolbarPlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );
    // as the analysis panel: before preload plugin 99 and authorization plugin 100
    MR::MultiListener<MR::PreDrawListener>::connect( viewer_, 98 );
}

void QuickAccessToolbarPlugin::shutdown()
{
    MR::MultiListener<MR::PreDrawListener>::disconnect();
    MR::ViewerPlugin::shutdown();
}

void QuickAccessToolbarPlugin::preDraw_()
{
    const auto ribbonMenu = MR::getViewerInstance().getMenuPluginAs<MR::RibbonMenu>();
    if ( !ribbonMenu )
        return;
    const auto& uiConfig = ribbonMenu->getMenuUIConfig();
    if ( uiConfig.topLayout == MR::RibbonTopPanelLayoutMode::None || !uiConfig.drawToolbar )
        return;
    drawToolbar_( *ribbonMenu );
    drawCompassSettings_();

    // after panel, out of its style
    const bool open = open_.isOpen();
    if ( tabCenter_ && SI::UI::panelToggleTab( "##QuickAccessToggleTab", SI::UI::PanelEdge::Top, open, *tabCenter_ ) )
        open_.setOpen( !open );
}

void QuickAccessToolbarPlugin::drawToolbar_( MR::RibbonMenu& ribbonMenu )
{
    tabCenter_.reset();
    compassSettingsPos_.reset();

    // offset between main toolbar and Quick Actions toolbar
    const float topOffset = MLHelpers::getConfig<float, "technical.QuickAccessWidget.topOffset">();
    const bool allowChangeToolbar = MLHelpers::getConfig<bool, "technical.QuickAccessWidget.allowChangeToolbar">();

    QUICK_ACCESS_TOOLBAR_STYLE_GUARD;

    int itemCount = 0;
    int droppedItemCount = 0; // the compass arrow takes as much room as the drop part of a button
    // TODO calc if list changed
    // Active Jaw may be left out by config, counted and drawn alike so width matches what stands there
    const bool activeJawShown = ActiveJaw::buttonInQuickAccess();
    const auto shown = [activeJawShown]( const std::string& item )
    {
        return activeJawShown || item != ActiveJaw::cMenuItemName;
    };

    for ( const auto& item : ribbonMenu.getToolbar().getItemsList() )
    {
        const auto& items = MR::RibbonSchemaHolder::schema().items;
        auto it = items.find( item );
        if ( it == items.end() || !shown( item ) )
            continue;
        ++itemCount;
        if ( it->second.item->type() == MR::RibbonItemType::ButtonWithDrop || sHasCompassArrow( item ) )
            ++droppedItemCount;
    }

    if ( itemCount == 0 )
        return;

    if ( allowChangeToolbar )
    {
        ++itemCount; // for 3-dots setting button
    }

    const auto& buttonDrawer = ribbonMenu.getRibbonButtonDrawer();
    const float menuScaling = MR::UI::scale();

    auto windowPadding = ImGui::GetStyle().WindowPadding;
    auto itemSpacing = ImGui::GetStyle().ItemSpacing;

    const ImVec2 itemSize = {
        MR::cQuickAccessBarHeight * menuScaling - 2.0f * windowPadding.y,
        MR::cQuickAccessBarHeight * menuScaling - 2.0f * windowPadding.y };

    const float currentWidth = windowPadding.x * 2 + itemSize.x * itemCount +
        itemSize.x * MR::cSmallItemDropSizeModifier * droppedItemCount + itemSpacing.x * ( itemCount - 1 );

    const MR::Vector2i sceneSize = ribbonMenu.getSceneSize();
    if ( currentWidth >= MR::getViewerInstance().framebufferSize.x - sceneSize.x )
        return; // don't show quick panel if window is too small

    const float windowPosX =
        std::max( MR::getViewerInstance().framebufferSize.x / 2.f - currentWidth / 2.f, sceneSize.x - 1.0f );

    const int currentTopPanelHeight = ribbonMenu.getTopPanelCurrentHeight();
    const auto winPos =
        ImVec2( windowPosX, float( currentTopPanelHeight ) * menuScaling - 1 + topOffset * menuScaling );
    auto windowSize = ImVec2( currentWidth, MR::cQuickAccessBarHeight * menuScaling );

    // tab in middle under panel; panel closed, tab stands where panel begins. Without tabs always open
    if ( HelpersUI::panelToggleTabsShown() )
    {
        const bool open = open_.isOpen();
        const float halfTabHeight = SI::UI::panelToggleTabSize( SI::UI::PanelEdge::Top ).y * 0.5f;
        tabCenter_ = ImVec2(
            winPos.x + currentWidth * 0.5f,
            open ? winPos.y + windowSize.y + cToggleTabGapUnscaled * menuScaling + halfTabHeight
                 : winPos.y + halfTabHeight );
        if ( !open )
            return;
    }

    ImGui::SetNextWindowSize( windowSize, ImGuiCond_Always );
    MR::ImGuiMV::SetNextWindowPosMainViewport( winPos, ImGuiCond_Always );

    ImGui::Begin(
        "QuickAccess##[rect_allocator_ignore]", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
            ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoDocking );

    const MR::DrawButtonParams params{
        MR::DrawButtonParams::SizeType::Small, itemSize, MR::cMiddleIconSize, MR::DrawButtonParams::RootType::Toolbar };

    const MR::ItemMap& items = MR::RibbonSchemaHolder::schema().items;

    MR::UI::TestEngine::pushTree( "Toolbar" );

    for ( const auto& item : ribbonMenu.getToolbar().getItemsList() )
    {
        if ( !shown( item ) )
            continue;
        auto it = items.find( item );
        if ( it == items.end() )
        {
            Logs::warn( "Plugin \"{}\" not found!", item );
            continue;
        }

        if ( item == "Front" || item == cCompassItemName || item == "Sculpting Tools" || item == "Single Viewport" )
        {
            const ImVec2 currentCursor = ImGui::GetCursorPos() + ImGui::GetWindowPos();
            const ImVec2 pt1 = ImVec2( currentCursor.x - itemSpacing.x / 2, currentCursor.y - windowPadding.y );
            const ImVec2 pt2 = ImVec2( pt1.x, currentCursor.y + itemSize.y + windowPadding.y );

            ImDrawList* drawlist = ImGui::GetCurrentWindow()->DrawList;
            drawlist->AddLine( pt1, pt2, SI::UI::styleColor( cToolbarSeparatorStyle, ImGuiCol_Border ).getUInt32() );
        }

        const ImVec2 buttonMin = ImGui::GetCursorScreenPos();
        if ( item == ActiveJaw::cMenuItemName )
            drawActiveJawButton_( it->second, itemSize );
        else
            buttonDrawer.drawButtonItem( it->second, params );

        if ( sHasCompassArrow( item ) )
        {
            ImGui::SameLine( 0.f, 0.f );
            drawCompassArrow_( it->second, itemSize, buttonMin );
        }

        ImGui::SameLine();
    }

    MR::UI::TestEngine::popTree(); // "Toolbar"

    if ( allowChangeToolbar )
    {
        ImGui::SetCursorPosX( ImGui::GetCursorPosX() - ImGui::GetStyle().ItemSpacing.x / 2.f );

        QUICK_ACCESS_TOOLBAR_SETTINGS_BUTTON_STYLE_GUARD;
        QUICK_ACCESS_TOOLBAR_DISABLED_BUTTON_STYLE_GUARD;
        QUICK_ACCESS_TOOLBAR_TEXT_STYLE_GUARD;

        ImFont* font = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Icons );
        if ( font )
        {
            ImGui::PushFont( font, itemSize.y * 0.5f );
        }

        constexpr const char* text = cVerticalEllipsisStr;
        const ImVec2 textSize = ImGui::CalcTextSize( text );
        const ImVec2 textPos{
            ImGui::GetCursorPosX() + ( itemSize.x - textSize.x ) / 2.f,
            ImGui::GetCursorPosY() + ( itemSize.y - textSize.y ) / 2.f };

        if ( ImGui::Button( "##ToolbarCustomizeBtn", itemSize ) )
            ribbonMenu.getToolbar().openCustomize();

        ImGui::SetCursorPos( textPos );
        ImGui::Text( "%s", text );

        if ( font )
        {
            ImGui::PopFont();
        }
    }

    ImGui::End();

    if ( allowChangeToolbar )
    {
        ribbonMenu.getToolbar().drawCustomize();
    }
}

void QuickAccessToolbarPlugin::drawActiveJawButton_( const MR::MenuItemInfo& info, const ImVec2& itemSize ) const
{
    const std::string disableReason = info.item->isAvailable( {} );
    const bool enabled = disableReason.empty();

    // A jaw is always chosen, so the button is never off: at rest it stands on a ground of its own, named
    // by the style, and the outline around it comes with the svg.
    const bool pressed = SI::UI::quickAccessIconButton(
        ActiveJaw::icon( ActiveJaw::get() ), { itemSize.x, itemSize.y }, "##ActiveJaw", enabled, "ActiveJawButton" );

    if ( ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) )
        SI::UI::ribbonItemTooltip( info, info.item->getDynamicTooltip(), disableReason );
    if ( pressed && pressItem_ )
        pressItem_( info.item );
}

void QuickAccessToolbarPlugin::drawCompassArrow_(
    const MR::MenuItemInfo& info, const ImVec2& itemSize, const ImVec2& buttonMin )
{
    const ImVec2 arrowSize{ itemSize.x * MR::cSmallItemDropSizeModifier, itemSize.y };
    const ImVec2 arrowMin = ImGui::GetCursorScreenPos();

    // the settings are those of the compass at work: the arrow waits for it to be turned on
    const auto* const compass = ExperimentalCompassPlugin::instance();
    // where the compass cannot be turned on, the reason is that of its button
    std::string disableReason = info.item->isAvailable( {} );
    if ( disableReason.empty() && !( compass && compass->isEnabled() ) )
        disableReason = s_tr( "Turn on Dental Object Control first" );
    const bool pressed = SI::UI::quickAccessIconButton(
        cCompassArrowIcon, { arrowSize.x, arrowSize.y }, "##CompassSettingsArrow", disableReason.empty(),
        cCompassArrowStyle, ImDrawFlags_RoundCornersRight, compassSettingsOpen_ );
    if ( ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) )
        SI::UI::ribbonItemTooltip( info, s_tr( "Hotkeys and settings" ), disableReason );
    if ( pressed )
    {
        compassSettingsOpen_ = !compassSettingsOpen_;
        Logs::info( "Compass settings {} by the arrow", compassSettingsOpen_ ? "opened" : "closed" );
        // where the user left them is out of sight now - the application window got smaller, or went to
        // another monitor: they open under the button again
        const ImVec2 viewportSize = ImGui::GetMainViewport()->Size;
        if ( compassSettingsOpen_ && compassSettingsMovedPos_ &&
             ( compassSettingsMovedPos_->x < 0.f || compassSettingsMovedPos_->y < 0.f ||
               compassSettingsMovedPos_->x > viewportSize.x - arrowSize.x ||
               compassSettingsMovedPos_->y > viewportSize.y - arrowSize.y ) )
            compassSettingsMovedPos_.reset();
    }

    // in the space of the main viewport, which SetNextWindowPosMainViewport shifts by its position itself
    compassSettingsPos_ = MR::ImGuiMV::Screen2WindowSpaceImVec2(
        ImVec2( buttonMin.x, arrowMin.y + arrowSize.y + ImGui::GetStyle().WindowPadding.y ) );
}

void QuickAccessToolbarPlugin::drawCompassSettings_()
{
    if ( !compassSettingsOpen_ )
        return;
    auto* const compass = ExperimentalCompassPlugin::instance();
    // the panel was closed or has no room this frame, or the compass was turned off
    if ( !compassSettingsPos_ || !compass || !compass->isEnabled() )
    {
        compassSettingsOpen_ = false;
        Logs::info( "Compass settings closed: the arrow is not shown or the compass is off" );
        return;
    }

    const float width = cCompassSettingsWidth * MR::UI::scale();
    ImGui::SetNextWindowSizeConstraints( { width, 0.f }, { width, FLT_MAX } );

    // Under the button until the user drags them away, and then where they were left, for the rest of
    // the session. Not a frame of the drag is overridden: ImGui has already moved the window by then
    constexpr char cWindowName[] = "CompassSettings##[rect_allocator_ignore]";
    const ImGuiWindow* const existing = ImGui::FindWindowByName( cWindowName );
    const bool beingMoved = existing && ImGui::GetCurrentContext()->MovingWindow == existing;
    if ( !beingMoved )
    {
        if ( compassSettingsMovedPos_ )
            MR::ImGuiMV::SetNextWindowPosMainViewport( *compassSettingsMovedPos_, ImGuiCond_Appearing );
        else
            MR::ImGuiMV::SetNextWindowPosMainViewport( *compassSettingsPos_, ImGuiCond_Always );
    }

    // A dialog of a plugin without its header, on the style every dialog stands on; dragged by any
    // place free of controls
    HelpersUI::WithStyle dialogStyle( SI::UI::cDialogBaseStyle );
    ImGui::Begin(
        cWindowName, nullptr,
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking );
    compass->drawSettings();
    if ( beingMoved || compassSettingsMovedPos_ )
        compassSettingsMovedPos_ = MR::ImGuiMV::Screen2WindowSpaceImVec2( ImGui::GetWindowPos() );
    ImGui::End();
}

MRVIEWER_PLUGIN_REGISTRATION( QuickAccessToolbarPlugin );
