#include "SmileInspectorViewerSetup.h"

#include "resource.h"

#include "SmileInspectorPlugins/AboutPlugin.h"
#include "SmileInspectorPlugins/BillingWidget.h"
#include "SmileInspectorPlugins/ExportToViewerPlugin.h"
#include "SmileInspectorPlugins/PluginsManager.h"
#include "SmileInspectorPlugins/QuickAccessToolbarPlugin.h"
#include "SmileInspectorPlugins/RegisterShortcuts.h"
#include "SmileInspectorPlugins/ResetDialogsPositionPlugin.h"
#include "SmileInspectorPlugins/SectionPlugin.h"

#include "SmileInspectorCommonPlugins/AppStatePlugin.h"
#include "SmileInspectorCommonPlugins/AuthorizationPlugin.h"
#include "SmileInspectorCommonPlugins/BottomPanelController.h"
#include "SmileInspectorCommonPlugins/CaseInfoPlugin.h"
#include "SmileInspectorCommonPlugins/MultiViewport.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/PreloadPlugin.h"
#include "SmileInspectorCommonPlugins/PreviewScreenshots.h"
#include "SmileInspectorCommonPlugins/ProductDescriptionLabel.h"
#include "SmileInspectorCommonPlugins/RevisionsPlugin.h"
#include "SmileInspectorCommonPlugins/RibbonExpander.h"
#include "SmileInspectorCommonPlugins/SceneListWidget.h"
#include "SmileInspectorCommonPlugins/ShortcutManager.h"
#include "SmileInspectorCommonPlugins/ShortcutsCommands.h"
#include "SmileInspectorCommonPlugins/ShortcutsPlugin.h"
#include "SmileInspectorCommonPlugins/ShortcutsUtils.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIStyleManager.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"
#include "SmileInspectorCommonPlugins/UpdateRibbonMenu.h"
#include "SmileInspectorCommonPlugins/ViewerSettingsPlugin.h"

#include "SmileInspectorBasicUtils/AppTheme.h"
#include "SmileInspectorBasicUtils/ColorPalette.h"
#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagementOpenRequest.h"
#include "DataModelUtils/ConfigServiceSync.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/ExternalStorage.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/L10nDictionary.h"
#include "DataModelUtils/LibrariesManager.h"
#include "DataModelUtils/TaskManager.h"
#include "DataModelUtils/WebServices/ConfigurationService.h"
#include "DataModelUtils/WebServices/ProcessDeepLinkMac.h"
#include "DataModelUtils/WebServices/ProcessDeepLinkWin.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"
#include "DataModelUtils/WebServices/WebLogService.h"
#include "DataModelUtils/Workflow/WorkflowState.h"

#include "Geometry/GeometryDumper.h"

#include "Settings/AppConfig.h"
#include "Utils/StringUtils.h"

#include "MRCommonPlugins/ViewerButtons/MRIOFilesMenuItems.h"
#include "MRCommonPlugins/ViewerButtons/MRSceneControlMenuItems.h"

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRSystem.h"
#include "MRMesh/MRSystemPath.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRItemEnabledPerViewport.h"
#include "MRViewer/MRLocale.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRSaveOnClose.h"
#include "MRViewer/MRSceneCache.h"
#include "MRViewer/MRToolbar.h"
#include "MRViewer/MRUITestEngine.h"
#include "MRViewer/MRViewerSignals.h"
#include "MRViewer/MRViewerTitle.h"

#ifdef EMSCRIPTEN
#include <emscripten/emscripten.h>
#endif

#ifdef _WIN32
#pragma warning( push )
#pragma warning( disable : 4005 )
#include <Windows.h>
#undef max
#undef min
#undef small
#undef interface
#pragma warning( pop )
#endif

#if defined( _WIN32 ) && !defined( VIEWER_ONLY )
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

namespace
{

const std::string cOrthographicViewConfigKey = "orthographic";
const std::string cSceneControlsConfigKey = "sceneControls";
const std::string cMainWindowSizeConfigKey = "mainWindowSize";
const std::string cMainWindowMaximizedConfigKey = "mainWindowMaximized";
const std::string cRibbonLeftWindowSizeConfigKey = "ribbonLeftWindowSize";
const std::string cScrollForceConfigKey = "scrollForce";

const int AxesCubeOffsetX = -100;
const int AxesCubeOffsetY = -100;

#define HEADER_QUICK_ACCESS_TOOLBAR_STYLE_GUARD \
    HelpersUI::WithStyle headerQaToolbarStyleGuard( "HeaderQuickAccessToolbar" );

#define HEADER_QUICK_ACCESS_TOOLBAR_SEARCH_BUTTON_STYLE_GUARD \
    HelpersUI::WithStyle headerQaToolbarSearchButtonStyleGuard( "HeaderQuickAccessToolbarSearchButton" );

// icons of header buttons, whether a ribbon item stands behind the button or not
constexpr char cSignOutIcon[] = "sign_out.svg";
constexpr char cAboutIcon[] = "about.svg";
constexpr char cCaseInfoIcon[] = "folder_info.svg";
constexpr char cShortcutsIcon[] = "hotkeys.svg";
// Help: SI::UI::cHelpIcon, the same mark the dialogs draw beside their names

// Icon in header button sized as MeshLib sizes png of header quick access on left, so both sides match
MR::Vector2f sHeaderIconSize()
{
    const float side = std::round( 32.f * MR::cHeaderQuickAccessIconSize / MR::cBigIconSize * MR::UI::scale() );
    return { side, side };
}

void sMountAppDataFolder()
{
    const auto callbackAfterSynchronized = []()
    {
        // call in main thread
        MR::CommandLoop::appendCommand(
            []
            {
                EventDataAppFolderSynchronized eventData{ Application::dataFolder() };
                DataModel::signal()( { Event::Type::AppFolderSynchronized, &eventData } );
            },
            MR::CommandLoop::StartPosition::AfterWindowInit );
    };
    Utils::Platform::mountFolder( Application::dataFolder(), callbackAfterSynchronized );
}

#if ( defined( _WIN32 ) || defined( __APPLE__ ) ) && !defined( VIEWER_ONLY )
// Answer to link clicked in browser: window comes forward, restored if minimized. Main thread only
void sFocusWindow()
{
    auto* window = MR::getViewerInstance().window;
    if ( glfwGetWindowAttrib( window, GLFW_ICONIFIED ) )
        glfwRestoreWindow( window );
    glfwFocusWindow( window );
}

void sBringWindowToFront()
{
    MR::CommandLoop::appendCommand( sFocusWindow, MR::CommandLoop::StartPosition::AfterWindowInit );
}

void sAcceptHandedOverToken()
{
    MR::CommandLoop::appendCommand(
        []
        {
            if ( WebServices::WebAuthorization::instance().acceptSavedAuthData() )
                sFocusWindow();
        },
        MR::CommandLoop::StartPosition::AfterWindowInit );
}
#endif

#if defined( __APPLE__ ) && !defined( VIEWER_ONLY )
// A link of an action this version does not know: told in the window, as Windows tells it before the start
void sTellLinkNeedsNewerVersion()
{
    MR::CommandLoop::appendCommand(
        []
        {
            sFocusWindow();
            HelpersUI::ImGuiShowModalDialog(
                { .dialogType = HelpersUI::ModalDialogType::Warning,
                  .name = s_tr( "Unable to Open Link" ),
                  .texts = { s_tr( "This link needs a newer version of the application." ) } } );
        },
        MR::CommandLoop::StartPosition::AfterWindowInit );
}
#endif

#if defined( _WIN32 ) && !defined( VIEWER_ONLY )
// The window of this instance, or nullptr when it runs without one. Any thread: GLFW lets the native handle be read
void* sNativeWindow()
{
    const auto window = MR::getViewerInstance().window;
    return window ? glfwGetWin32Window( window ) : nullptr;
}

// A case opened here is marked for links started later: one to it brings this window forward instead of coming here.
// From CasePreload, on the worker that opens it - a second click during the opening finds the case taken - till
// CasePostClosed, which a failed opening sends too
void sMarkOpenCaseForLinks()
{
    DataModel::signal().connect(
        []( const Event& event )
        {
            if ( event.type() == Event::Type::CasePreload )
            {
                if ( const auto data = reinterpret_cast<const EventDataCasePreload*>( event.data() ) )
                    WebServices::markOpenCase( data->cloudId, sNativeWindow() );
            }
            else if ( event.type() == Event::Type::CaseOpened )
            {
                if ( DataModel::isCaseOpenedFromCMS() )
                    WebServices::markOpenCase( DataModel::Case::instance().getCloudCMSId(), sNativeWindow() );
            }
            else if ( event.type() == Event::Type::CasePostClosed )
                WebServices::unmarkOpenCase();
        } );
}
#endif

} // namespace

namespace SmileInspectorApp
{

ShowStatisticPlugin* showStatisticInstance{ nullptr };

// Ribbon

#define DEV_TOOTLS // EK: typo!!

void RibbonMenu::init( MR::Viewer* _viewer )
{
    // the Palmer glyphs are in both of our files: Regular is merged into the regular fonts, SemiBold is a base
    // built-in only: interface fonts load before the account's arrive, so they would differ by platform and run
    const auto font = []( const char8_t* name )
    {
        return Utils::Platform::findFontFile( name, Utils::Platform::FontSource::BuiltIn );
    };
    const MR::RibbonFontManager::FontFilePaths fontPaths = {
        font( u8"SmileInspectorPalmer.ttf" ),
        font( u8"NotoSansCJK-Regular.ttc" ),
        font( u8"SmileInspectorPalmerSemiBold.ttf" ),
        font( u8"NotoSansMono-Regular.ttf" ),
        font( u8"fa-solid-900.ttf" ),
    };
    getFontManager().setNewFontPaths( fontPaths );

    i18n::init(); // SP::here is the place to init i18n with user/customer specific dictionary
    PluginsManager::setPluginsManagerInstance( PluginsManager::getPluginsManagerInstance() );
    MR::RibbonMenu::init( _viewer );
    if ( const auto quickAccess = QuickAccessToolbarPlugin::instance() )
        quickAccess->setPressItem( [this]( const std::shared_ptr<MR::RibbonMenuItem>& item )
                                   { itemPressed_( item ); } );
    bottomPanelController_ = std::make_unique<BottomPanelController>();

    if ( const auto sceneListWidget = SceneListWidget::instance() )
    {
        sceneListWidget->initialize();
    }

    HelpersUI::StyleManager::instance().initStyles();

    themeChangedEventHandler_ = MR::ColorTheme::instance().onChanged( [this]() { fixImGuiStyle_(); } );
    configChangedEventHandler_ = DataModel::onConfigParamsChanged( [this]() { fixImGuiStyle_(); } );
    if ( useDocking() )
    {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        ImGui::GetIO().ConfigDockingAlwaysTabBar = true;
        connectionPreDraw_ = _viewer->signals().preDrawSignal.connect( [this]() { preDrawHandler_(); } );
    }
}

void RibbonMenu::disconnect()
{
    MR::RibbonMenu::disconnect();
    if ( connectionPreDraw_.connected() )
    {
        connectionPreDraw_.disconnect();
    }
}

void RibbonMenu::drawAdditionalWindows()
{
    const auto& uiConfig = getMenuUIConfig();

    const bool cShowTopPanel = uiConfig.topLayout != MR::RibbonTopPanelLayoutMode::None;
    const bool cShowAny = cShowTopPanel || uiConfig.drawScenePanel;

    if ( cShowTopPanel )
    {
        drawTopPanel_( uiConfig.topLayout == MR::RibbonTopPanelLayoutMode::RibbonWithTabs, uiConfig.centerRibbonItems );

        drawActiveBlockingDialog_();
        drawActiveNonBlockingDialogs_();
    }

    if ( uiConfig.drawScenePanel )
        drawRibbonSceneList_();

    if ( uiConfig.drawViewportTags )
        drawRibbonViewportsLabels_();

    if ( cShowTopPanel )
        drawActiveList_();

    if ( cShowAny )
        draw_helpers();

    if ( uiConfig.drawNotifications )
        drawNotifications_();

    prevFrameSelectedObjectsCache_ =
        MR::SceneCache::getAllObjects<const MR::Object, MR::ObjectSelectivityType::Selected>();
}

void RibbonMenu::updateViewportSize()
{
    fixViewportsSize_( MR::getViewerInstance().framebufferSize.x, MR::getViewerInstance().framebufferSize.y );
    clipboard_.reset(); // erase old handler implicitly before creating new one
    clipboard_ = std::make_unique<PlatformUI::ClipboardProvider>();
}

void RibbonMenu::fixImGuiStyle_()
{
    // What ImGui paints an element no style of ours covers with. The accent and its tints come from the
    // palette: an account brands them in its theme, and has nothing to override in the configuration.
    const MR::Color accent = ColorPalette::colorOf( "Accent" );
    const auto accentAt = [&accent]( const uint8_t opacity ) -> ImVec4
    {
        MR::Color tinted = accent;
        tinted.a = opacity;
        return tinted;
    };
    const ImVec4 activeElementColor = accent;
    const ImVec4 hoveredElementColor = accentAt( 51 );
    const ImVec4 elementColor = ColorPalette::colorOf( { .name = "Accent", .opacity = 25, .over = "FrameBackground" } );
    ImVec4 cursorColor = MLHelpers::getConfig<MR::Color, "technical.RibbonColors.cursorColor">();

    ImGuiStyle& style = ImGui::GetStyle();
    style.Colors[ImGuiCol_HeaderActive] = activeElementColor;
    style.Colors[ImGuiCol_HeaderHovered] = hoveredElementColor;
    style.Colors[ImGuiCol_Header] = elementColor;
    style.Colors[ImGuiCol_FrameBgHovered] = hoveredElementColor;
    // ImGuiCol_FrameBg is left as the theme sets it, from FrameBackground: a field at rest is white, and
    // an account that wants it otherwise says so by name instead of being overruled from here.
    style.Colors[ImGuiCol_ButtonHovered] = hoveredElementColor;
    style.Colors[ImGuiCol_Button] = elementColor;
    style.Colors[ImGuiCol_ButtonActive] = activeElementColor;
    style.Colors[ImGuiCol_InputTextCursor] = cursorColor;

    // to reduce visual "jaggies" or stair-step artifacts when rendering UI-element rounded borders or diagonal edges
    style.AntiAliasedFill = true;
    style.AntiAliasedLines = true;

    // Rounded corners for the windows the application does not draw itself - the progress bar of MeshLib
    // among them. Our own dialogs set the very same radius over this one, from the style it comes from here.
    style.WindowRounding = SI::UI::styleFloat( SI::UI::cDialogBaseStyle, "WindowRounding" );

    const ImVec4 sliderGrabColor = accent;
    const ImVec4 sliderGrabActiveColor = accentAt( 204 );
    const ImVec4 checkMarkColor = accent;

    style.Colors[ImGuiCol_SliderGrab] = sliderGrabColor;
    style.Colors[ImGuiCol_SliderGrabActive] = sliderGrabActiveColor;
    style.Colors[ImGuiCol_CheckMark] = checkMarkColor;
}

void RibbonMenu::toggleInfoDialog()
{
    showStatistics_ = !showStatistics_;
}

void RibbonMenu::postRescale_( float x, float y )
{
    MR::RibbonMenu::postRescale_( x, y );

    // Deferred: the base queues a reset of the whole ImGui style, ours has to run after it
    MR::CommandLoop::appendCommand(
        [this]()
        {
            fixImGuiStyle_();
            // and two frames once it is in place: a window fits itself to the content of the frame
            // before, so the first of them measures the dialogs anew and the second sizes them by it.
            // The event every queued command posts brings no frame after the last of them
            MR::getViewerInstance().incrementForceRedrawFrames( 2 );
        } );
}

float RibbonMenu::drawHeaderHelpers_( float requiredTabSize )
{
    const float menuScaling = MR::UI::scale();

    // get plugin if it is registered as ribbon item
    const auto getMenuItemInfo = []( const MR::RibbonMenuItem* plugin ) -> std::optional<MR::MenuItemInfo>
    {
        if ( plugin )
        {
            const auto& items = MR::RibbonSchemaHolder::schema().items;
            auto it = items.find( plugin->name() );
            if ( it != items.end() )
                return it->second;
        }
        return {};
    };

    struct Button
    {
        std::optional<MR::MenuItemInfo> menuItemInfo;
        void ( RibbonMenu::*funcDrawer )();
        bool isSearchButton = false;
        const char* svgIcon = nullptr; // of button drawn for ribbon item
        bool isBillingWidget = false;
    };

    // buttons in reversed order from right to left !!!
    static std::vector<Button> buttons;
    if ( buttons.empty() )
    {
        // sign-out
        if ( AuthorizationPlugin::instance() )
            buttons.push_back(
                { getMenuItemInfo( SignOutMenuItem::instance() ), &RibbonMenu::drawSignOutButton_, false,
                  cSignOutIcon } );

        // search
        buttons.push_back( { {}, &RibbonMenu::drawSearchButton_, true } );

        // case info
        if ( const auto caseInfoPlugin = CaseInfoPlugin::instance() )
            buttons.push_back(
                { getMenuItemInfo( caseInfoPlugin ), &RibbonMenu::drawCaseInfoButton_, false, cCaseInfoIcon } );

        // help link
        buttons.push_back( { {}, &RibbonMenu::drawHelpButton_ } );

        // shortcuts

        if ( const auto shortcutsPlugin = ShortcutsPlugin::instance() )
            buttons.push_back(
                { getMenuItemInfo( shortcutsPlugin ), &RibbonMenu::drawShortcutsButton_, false, cShortcutsIcon } );
        else
            buttons.push_back( { {}, &RibbonMenu::drawShortcutsButton_ } );

        // about
        if ( const auto aboutPlugin = AboutPlugin::instance() )
            buttons.push_back( { getMenuItemInfo( aboutPlugin ), &RibbonMenu::drawAboutButton_, false, cAboutIcon } );
#ifndef EMSCRIPTEN
        // reset ImGui windows
        if ( ResetDialogsPositionPlugin::instance() )
            buttons.push_back( { {}, &RibbonMenu::drawResetGuiButton_ } );
#endif

        // Billing widget — LAST entry so it ends up visually leftmost in this right-aligned
        // group, sitting just to the left of the icon buttons (About / reset / etc.).
        // Variable width, resolved per frame.
        buttons.push_back( { {}, &RibbonMenu::drawBillingWidget_, false, nullptr, true } );
    }

    const float widthItem = 40.f;

    // Variable-width entries: search and billing widget. Resolve billing width up-front
    // so availWidth is correct.
    const float billingWidth = SmileInspector::BillingWidget::instance().getWidth( menuScaling );

    int regularSlotCount = 0;
    for ( const auto& button : buttons )
        if ( !button.isSearchButton && !button.isBillingWidget )
            ++regularSlotCount;

    auto availWidth =
        ImGui::GetContentRegionAvail().x - regularSlotCount * widthItem * menuScaling - billingWidth * menuScaling;
    // searher area
    searcher_.setSmallUI( availWidth - requiredTabSize < searcher_.getSearchStringWidth() * menuScaling );
    auto searcherWidth = searcher_.getWidthMenuUI();
    // avail region minus search area width
    availWidth -= searcherWidth * menuScaling;

    // start pos without spacing from right side of screen
    const float startPos = widthItem - 10.f;
    float pos = 0.f;
    for ( const auto& button : buttons )
    {
        if ( button.isSearchButton )
        {
            pos += searcherWidth;
        }
        else if ( button.isBillingWidget )
        {
            if ( billingWidth <= 0.f )
                continue; // not yet authorized, no slot reserved
            pos += billingWidth;
        }
        else
        {
            pos += pos ? widthItem : startPos;
        }

        ImGui::SetCursorPos( ImVec2(
            float( MR::getViewerInstance().framebufferSize.x ) - pos * menuScaling, MR::cTabYOffset * menuScaling ) );

        if ( button.menuItemInfo )
            drawHeaderItemButton_( *button.menuItemInfo, button.svgIcon );
        else
            ( this->*button.funcDrawer )();
    }
    return availWidth;
}

void RibbonMenu::drawSearchButton_()
{
    HEADER_QUICK_ACCESS_TOOLBAR_SEARCH_BUTTON_STYLE_GUARD;

    MR::RibbonMenu::drawSearchButton_();
}

void RibbonMenu::preDrawHandler_()
{
    if ( useDocking() )
    {
        // inspired by
        // ImGui::DockSpaceOverViewport( 0, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode );
        auto viewport = ImGui::GetMainViewport();

        // Submit a window filling the entire viewport
        ImGui::SetNextWindowPos( addVec( viewport->WorkPos, { 0.f, (float)getTopPanelCurrentHeight() } ) );
        ImGui::SetNextWindowSize( addVec(
            viewport->WorkSize,
            { 0.f, -( bottomPanelController_->getFixedPanelHeight() + (float)getTopPanelCurrentHeight() ) } ) );
        ImGui::SetNextWindowViewport( viewport->ID );

        ImGuiWindowFlags host_window_flags = 0;
        host_window_flags |= ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking;
        host_window_flags |=
            ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoBackground;

        char label[32];
        ImFormatString( label, IM_ARRAYSIZE( label ), "WindowOverViewport_%08X", viewport->ID );

        ImGui::PushStyleVar( ImGuiStyleVar_WindowRounding, 0.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_WindowBorderSize, 0.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 0.0f, 0.0f ) );
        ImGui::Begin( label, NULL, host_window_flags );
        ImGui::PopStyleVar( 3 );

        ImGui::DockSpace(
            ImGui::GetID( "DockSpace" ), ImVec2( 0.0f, 0.0f ), ImGuiDockNodeFlags_PassthruCentralNode, nullptr );

        ImGui::End();
    }
}

void RibbonMenu::drawHeaderQuickAccess_()
{
    const float menuScaling = MR::UI::scale();

    const auto availableWidth = MR::getViewerInstance().framebufferSize.x;
    const bool smallWindow = availableWidth < 600.0f * menuScaling;
    if ( !smallWindow )
    {
        const auto itemSpacing = ImVec2(
            MR::cHeaderQuickAccessXSpacing * menuScaling,
            ( MR::cTabHeight + MR::cTabYOffset - MR::cHeaderQuickAccessFrameSize ) * menuScaling * 0.5f );
        // a box as tall as a tab, with the mark centred in it - the same square the raster used to fill
        const float side = MR::cTabHeight * menuScaling;
        const ImVec2 corner = ImGui::GetCursorPos();
        ImGui::SetCursorPos( ImVec2( itemSpacing.x, itemSpacing.y - 2 * menuScaling ) );
        // without a logo the buttons start where they would have without the block at all
        ImGui::SetCursorPos( SI::UI::logoImage( { side, side } ) ? ImVec2( side + itemSpacing.x, 0.0f ) : corner );
    }
    MR::RibbonMenu::drawHeaderQuickAccess_();
}

void RibbonMenu::drawHeaderItemButton_( const MR::MenuItemInfo& info, const char* icon )
{
    const float buttonSize = MR::UI::scale() * MR::cTopPanelAditionalButtonSize;
    const std::string disableReason = info.item->isAvailable( {} );
    const bool enabled = disableReason.empty();

    bool pressed = false;
    {
        HEADER_QUICK_ACCESS_TOOLBAR_STYLE_GUARD;
        const std::string id = "##Header" + info.item->name();
        pressed = ImGuiHelpers::buttonIconicSvg(
            icon, sHeaderIconSize(), id.c_str(), { buttonSize, buttonSize }, nullptr,
            enabled ? nullptr : disableReason.c_str() );
    }

    // Outside header style: its white text is lost on tooltip. Disabled one has reason from helper
    if ( enabled && ImGui::IsItemHovered() )
    {
        const std::string dynamicTooltip = info.item->getDynamicTooltip();
        SI::UI::ribbonItemTooltip(
            info,
            dynamicTooltip.empty() ? MR::Locale::translate( info.tooltip.c_str(), info.localeDomainId )
                                   : dynamicTooltip );
    }
    // Tests press it by the item's name, the one the ribbon registers its own buttons under
    pressed = MR::UI::TestEngine::createButton( info.item->name(), { .disabledReason = disableReason } ) || pressed;
    if ( pressed )
        itemPressed_( info.item );
}

void RibbonMenu::drawSignOutButton_()
{
    const float menuScaling = MR::UI::scale();
    const float buttonSize = menuScaling * MR::cTopPanelAditionalButtonSize;

    HEADER_QUICK_ACCESS_TOOLBAR_STYLE_GUARD;

    if ( ImGuiHelpers::buttonIconicSvg(
             cSignOutIcon, sHeaderIconSize(), "##SignOutHeaderButton", { buttonSize, buttonSize } ) )
    {
        AuthorizationPlugin::instance()->signOut();
    }
}

void RibbonMenu::drawAboutButton_()
{
    const float menuScaling = MR::UI::scale();
    const float buttonSize = menuScaling * MR::cTopPanelAditionalButtonSize;

    HEADER_QUICK_ACCESS_TOOLBAR_STYLE_GUARD;

    if ( ImGuiHelpers::buttonIconicSvg(
             cAboutIcon, sHeaderIconSize(), "##AboutHeaderButton", { buttonSize, buttonSize } ) )
    {
        if ( auto aboutPlugin = AboutPlugin::instance() )
        {
            aboutPlugin->enable( !aboutPlugin->isEnabled() );
        }
    }
}

void RibbonMenu::drawCaseInfoButton_()
{
    const float menuScaling = MR::UI::scale();
    const float buttonSize = menuScaling * MR::cTopPanelAditionalButtonSize;

    HEADER_QUICK_ACCESS_TOOLBAR_STYLE_GUARD;

    auto caseInfoPlugin = CaseInfoPlugin::instance();
    const auto disableReason =
        caseInfoPlugin ? caseInfoPlugin->disableReason() : s_tr( "Case info plugin not registered." );

    if ( ImGuiHelpers::buttonIconicSvg(
             cCaseInfoIcon, sHeaderIconSize(), "##CaseInfoHeaderButton", { buttonSize, buttonSize }, nullptr,
             disableReason.c_str() ) )
    {
        PluginsManager::activatePlugin( caseInfoPlugin );
    }
}

void RibbonMenu::drawResetGuiButton_()
{
    const float menuScaling = MR::UI::scale();
    const float buttonSize = menuScaling * MR::cTopPanelAditionalButtonSize;

    HEADER_QUICK_ACCESS_TOOLBAR_STYLE_GUARD;

    auto resetDialogsPositionPlugin = ResetDialogsPositionPlugin::instance();
    const auto disableReason = resetDialogsPositionPlugin ? resetDialogsPositionPlugin->disableReason()
                                                          : s_tr( "Reset Dialogs Positions plugin not registered." );

    // Unstyled: the button belongs to the header toolbar, whose style is pushed by the guard above
    if ( ImGuiHelpers::buttonIconicSvg(
             "reset_dialogs_position.svg", sHeaderIconSize(), "##ResetDialogsPosition", { buttonSize, buttonSize }, "",
             disableReason.c_str() ) )

    {
        PluginsManager::activatePlugin( resetDialogsPositionPlugin );
    }
}

void RibbonMenu::drawShortcutsButton_()
{
    const float menuScaling = MR::UI::scale();
    const float buttonSize = menuScaling * MR::cTopPanelAditionalButtonSize;

    HEADER_QUICK_ACCESS_TOOLBAR_STYLE_GUARD;

    if ( ImGuiHelpers::buttonIconicSvg(
             cShortcutsIcon, sHeaderIconSize(), "##HotkeysHeaderButton", { buttonSize, buttonSize } ) )
    {
        if ( auto ribbonMenu = MR::Viewer::instance()->getMenuPluginAs<MR::RibbonMenu>() )
        {
            ribbonMenu->setShowShortcuts( !ribbonMenu->getShowShortcuts() );
        }
    }
}

void RibbonMenu::drawHelpButton_()
{
    const std::string& url = MLHelpers::getConfig<std::string, "technical.HelpButtonUrl">();
    drawHelpButton_( url );
}

void RibbonMenu::drawHelpButton_( const std::string& url )
{
    const float menuScaling = MR::UI::scale();
    const float buttonSize = menuScaling * MR::cTopPanelAditionalButtonSize;

    HEADER_QUICK_ACCESS_TOOLBAR_STYLE_GUARD;

    if ( ImGuiHelpers::buttonIconicSvg(
             SI::UI::cHelpIcon, sHeaderIconSize(), "##HelpHeaderButton", { buttonSize, buttonSize } ) )
    {
        MR::OpenLink( url );
    }
}

void RibbonMenu::drawBillingWidget_()
{
    const float menuScaling = MR::UI::scale();
    HEADER_QUICK_ACCESS_TOOLBAR_STYLE_GUARD;
    SmileInspector::BillingWidget::instance().draw( menuScaling );
}

void RibbonMenu::pushNotification( const MR::RibbonNotification& notification )
{
    // Suppress time notifications
    if ( notification.type != MR::NotificationType::Time )
        MR::RibbonMenu::pushNotification( notification );
}

void RibbonMenu::drawShortcutsWindow_()
{
    if ( !shortcutManager_ )
    {
        assert( false );
        return;
    }
    shortcutManager_->drawWindow();
}

void RibbonMenu::addSIRibbonItemShortcut_( const std::string& itemName, const ShortcutConfig& shortcut )
{
    if ( !shortcutManager_ )
    {
        assert( false );
        return;
    }
    auto itemIt = MR::RibbonSchemaHolder::schema().items.find( itemName );
    if ( itemIt != MR::RibbonSchemaHolder::schema().items.end() )
    {
        // The name from the config wins over the caption of the item: a button is named for what it
        // is, a shortcut for what it does, and "Active Jaw" reads as "Switch Active Jaw" in a list of
        // actions
        Shortcuts::ShortcutManager::ShortcutCommand command{
            shortcut.category, shortcut.userName.value_or( itemIt->first ),
            [item = itemIt->second.item, this]() { itemPressed_( item, getRequirements_( item ) ); } };
        command.order = shortcut.order.value_or( 0 );
        shortcutManager_->setShortcut( { shortcut.key, (int)shortcut.modifier }, command );
    }
#ifndef __EMSCRIPTEN__
    else
    {
        Logs::error( "Ribbon item not found: {}", itemName );
        assert( !"item not found" );
    }
#endif
}

void RibbonMenu::setupShortcuts_()
{
    if ( !shortcutManager_ )
    {
        shortcutManager_ = std::make_shared<Shortcuts::ShortcutManager>();
        Shortcuts::setShortcutManager( shortcutManager_ );
    }

    // connecting signals to events (KeyDown, KeyRepeat) with lowest priority
    shortcutManager_->connect( &MR::getViewerInstance(), INT_MAX );

    Shortcuts::registerShortcuts( shortcutManager_ );

    for ( const auto& name : getRibbonItemShortcutNames() )
    {
        addSIRibbonItemShortcut_( name, getShortcutByName( name ) );
    }
}

void RibbonMenu::readMenuItemsStructure_()
{
    HelpersUI::RibbonSchemaLoader loader;
    loader.loadSchema();

    resetQuickAccessList();
}

void RibbonMenu::drawItemsGroup_( const std::string& tabName, const std::string& groupName, DrawGroupConfig config )
{
    // Splits the config, taking off the part that describes the first `count` items. The counts apply to
    // the group's items in order: big ones first, then small-with-text, then small. A lambda and not a
    // free function because DrawGroupConfig is protected in MR::RibbonMenu.
    auto takeGroupConfig = []( DrawGroupConfig& rest, int count )
    {
        DrawGroupConfig head;
        head.numBig = std::min( count, rest.numBig );
        rest.numBig -= head.numBig;
        count -= head.numBig;
        head.numSmallText = std::min( count, rest.numSmallText );
        rest.numSmallText -= head.numSmallText;
        count -= head.numSmallText;
        head.numSmall = std::min( count, rest.numSmall );
        rest.numSmall -= head.numSmall;
        return head;
    };

    const auto [expander, expanderIndex] = HelpersUI::groupRibbonExpander( tabName + groupName );
    if ( !expander )
    {
        MR::RibbonMenu::drawItemsGroup_( tabName, groupName, config );
        return;
    }

    const auto& schemaItems = MR::RibbonSchemaHolder::schema().items;
    const auto itemIt = schemaItems.find( expander->name() );
    if ( itemIt == schemaItems.end() )
        return;

    // The toggle is the stage button itself and keeps its place among the items, the arrow is glued to
    // its right outside the table. The base draws whole groups only, so the list is briefly narrowed to
    // the part up to the toggle and then to the part after it; the map itself is not touched.
    auto& groupItems = MR::RibbonSchemaHolder::schema().groupsMap[tabName + groupName];
    const MR::MenuItemsList wholeGroup = groupItems;
    const int headCount = int( std::min( expanderIndex + 1, wholeGroup.size() ) );

    using RibbonColors = MR::ColorTheme::RibbonColorsType;
    const bool expanded = expander->expanded();

    const float stageLeft = ImGui::GetCursorScreenPos().x;

    const auto accent = MR::ColorTheme::getRibbonColor( RibbonColors::RibbonButtonActive );
    const auto accentHovered = MR::ColorTheme::getRibbonColor( RibbonColors::RibbonButtonActiveHovered );

    groupItems.assign( wholeGroup.begin(), wholeGroup.begin() + headCount );
    MR::RibbonMenu::drawItemsGroup_( tabName, groupName, takeGroupConfig( config, headCount ) );

    // Measured off the button itself, not off the region left in the window: an arrow as tall as the
    // latter grows the table down, and the next group then starts with a SetCursorPosY that ImGui reports
    // as an error.
    const float stageTop = ImGui::GetItemRectMin().y;
    const float stageBottom = ImGui::GetItemRectMax().y;
    const float stageHeight = std::max( stageBottom - stageTop, 1.f );

    // Zero spacing: the stage button and its arrow read as one segment
    ImGui::SameLine( 0.f, 0.f );

    // Right edge of the stage button: the cursor stands there after the SameLine above
    const float stageRight = ImGui::GetCursorScreenPos().x;

    // Pinned to the top of the button: the drawer lifts its buttons above the row, and a cursor left
    // where the layout put it would hang the arrow lower than the button it belongs to
    ImGui::SetCursorScreenPos( { stageRight, stageTop } );

    const float scaling = MR::UI::scale();
    const float iconSide = HelpersUI::ribbonExpanderIconSize() * scaling;
    const float buttonWidth = iconSide + 2.f * HelpersUI::ribbonExpanderPadding() * scaling;

    // The pale plate of an expanded stage: the ribbon would fill an active item with the accent colour and
    // whiten its icon. The button lives in a child window, composed over this one, so the plate stays under
    if ( expanded )
    {
        auto pale = accent;
        pale.a = uint8_t( std::lround( pale.a * HelpersUI::ribbonExpanderPlateOpacity() ) );
        ImGui::GetWindowDrawList()->AddRectFilled(
            { stageLeft, stageTop }, { stageRight, stageBottom }, pale.getUInt32(), ImGui::GetStyle().FrameRounding,
            ImDrawFlags_RoundCornersLeft );
    }

    // The plate of the arrow: only its right corners are rounded, the left side continues the stage
    // button, and ImGui has no per-corner rounding in the style. The state is read off the mouse because
    // the button that would report it is submitted afterwards.
    const ImVec2 arrowMin{ stageRight, stageTop };
    const ImVec2 arrowMax{ stageRight + buttonWidth, stageBottom };
    const bool arrowHovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect( arrowMin, arrowMax );
    const auto plate = expanded ? ( arrowHovered ? accentHovered : accent )
        : arrowHovered          ? MR::ColorTheme::getRibbonColor( RibbonColors::RibbonButtonHovered )
                                : MR::Color( 0, 0, 0, 0 );
    if ( plate.a > 0 )
        ImGui::GetWindowDrawList()->AddRectFilled(
            arrowMin, arrowMax, plate.getUInt32(), ImGui::GetStyle().FrameRounding, ImDrawFlags_RoundCornersRight );

    // Transparent throughout: the button only takes the click and feeds the test engine
    ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 0.f );
    for ( const auto colorId : { ImGuiCol_Button, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive } )
        ImGui::PushStyleColor( colorId, MR::Color( 0, 0, 0, 0 ).getUInt32() );

    const bool pressed =
        ImGuiHelpers::button( ( "##ribbonExpander" + groupName ).c_str(), { buttonWidth, stageHeight } );

    // The arrow sits on the caption line of the stage button, the way the ribbon puts the drop arrow of
    // Undo. Painted by hand: an icon aligned to the bottom of the whole button ends up at its very edge.
    const auto iconColor = MR::ColorTheme::getRibbonColor( expanded ? RibbonColors::TextEnabled : RibbonColors::Text );
    const float captionLine = ImGui::GetFrameHeight();
    const ImVec2 iconMin{
        std::round( arrowMin.x + ( buttonWidth - iconSide ) * 0.5f ),
        std::round( stageBottom - captionLine + ( captionLine - iconSide ) * 0.5f ) };
    if ( const auto icon = ImGuiHelpers::loadIconSVG(
             PathUtils::stringToPath( expander->icon() ), { iconSide, iconSide }, iconColor ) )
        ImGui::GetWindowDrawList()->AddImage(
            icon->getId(), iconMin, { iconMin.x + iconSide, iconMin.y + iconSide }, { 0.f, 1.f }, { 1.f, 0.f } );

    // Drawn here and not by the button: the helper of a dialog button paints a translucent plate that
    // lies over the captions of the neighbours. This repeats what the ribbon does for its own buttons.
    if ( ImGui::IsItemHovered() )
    {
        const auto& info = itemIt->second;
        SI::UI::ribbonItemTooltip( info, MR::Locale::translate( info.tooltip.c_str(), info.localeDomainId ) );
    }

    ImGui::PopStyleColor( 3 );
    ImGui::PopStyleVar();

    // The bar under an expanded stage. Drawn by hand: the ribbon marks an active item with a fill, and
    // the design asks for an underline instead. After the button, so that it lies on top of its plate.
    if ( expanded )
    {
        const float thickness = HelpersUI::ribbonExpanderUnderline() * scaling;
        if ( thickness > 0.f )
            ImGui::GetWindowDrawList()->AddRectFilled(
                { stageLeft, stageBottom - thickness }, { stageRight, stageBottom }, accent.getUInt32() );
    }

    if ( size_t( headCount ) < wholeGroup.size() )
    {
        ImGui::SameLine();
        groupItems.assign( wholeGroup.begin() + headCount, wholeGroup.end() );
        MR::RibbonMenu::drawItemsGroup_( tabName, groupName, config );

        // The tools an expanded stage reveals stand on a field of their own. Painted after them for the
        // same reason as the plate above: their child windows are composed over this one.
        const auto background = HelpersUI::ribbonExpanderGroupBackground();
        if ( background.a > 0 )
            ImGui::GetWindowDrawList()->AddRectFilled(
                { arrowMax.x, stageTop }, { ImGui::GetItemRectMax().x, stageBottom }, background.getUInt32() );
    }

    groupItems = wholeGroup;

    if ( pressed )
        itemPressed_( itemIt->second.item );
}

void RibbonMenu::drawRibbonViewportsLabels_()
{
    if ( isShowViewportLabels() )
    {
        MR::RibbonMenu::drawRibbonViewportsLabels_();
    }
    drawProductDescriptionLabel();
}

void RibbonMenu::drawRibbonSceneList_()
{
    if ( const auto sceneListWidget = SceneListWidget::instance() )
    {
        if ( sceneListWidget->isActive() )
        {
            MR::RibbonMenu::drawRibbonSceneList_();
        }
    }
}

bool RibbonMenu::drawCollapsingHeader_( const char* label, ImGuiTreeNodeFlags flags )
{
    std::string labelStr = label;

    if ( labelStr.find( "Smile" ) == 0 )
    {
        flags &= ImGuiTreeNodeFlags_DefaultOpen;
    }
    else
    {
        flags &= ~ImGuiTreeNodeFlags_DefaultOpen;
    }

    return MR::RibbonMenu::drawCollapsingHeader_( labelStr.c_str(), flags );
}

bool RibbonMenu::itemPressed_( const std::shared_ptr<MR::RibbonMenuItem>& item, const std::string& requirementsHint )
{
    const bool wasActive = item->isActive();
    // take name before, because item can become invalid during `action`
    const auto& name = item->name();
    const bool available = requirementsHint.empty();
    if ( !wasActive && !available )
        return false;

    ImGui::CloseCurrentPopup();

    bool stateChanged = false;
    if ( !wasActive )
    {
        if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        {
            if ( !PluginsManager::allowsWhenCaseLocked( item.get() ) )
            {
                MR::pushNotification( { .text = checkCaseEditable.error(), .type = MR::NotificationType::Error } );
                Logs::error( "{}, item: \"{}\" is not available", checkCaseEditable.error(), name );
                return false;
            }
        }
        if ( name == RevisionsPlugin::instance()->name() )
        {
            ImGuiWindow* window = ImGui::GetCurrentWindow();
            RevisionsPlugin::instance()->setDialogWindowPos( ImVec2{ window->Pos.x, window->Pos.y + window->Size.y } );
        }
        if ( ExportToViewerPlugin::instance() && name == ExportToViewerPlugin::instance()->name() )
        {
            ImGuiWindow* window = ImGui::GetCurrentWindow();
            ExportToViewerPlugin::instance()->setDialogWindowPos(
                ImVec2{ window->Pos.x, window->Pos.y + window->Size.y } );
        }
        stateChanged = PluginsManager::activatePlugin( item.get() );
    }
    else
    {
        stateChanged = item->action();
    }
    if ( !stateChanged )
        Logs::info( "Action item: \"{}\"", name );
    else
        Logs::info( "{} item: \"{}\"", wasActive ? std::string( "Deactivated" ) : std::string( "Activated" ), name );

    return stateChanged;
}

void RibbonMenu::fixViewportsSize_( int width, int height )
{
    if ( width == 0 || height == 0 )
        return;

    auto bottomPanelHeight = bottomPanelController_->getFixedPanelHeight();

    auto viewportsBounds = viewer->getViewportsBounds();
    auto minMaxDiff = viewportsBounds.max - viewportsBounds.min;

    // update scene viewports
    const float topPanelHeightScaled = this->getTopPanelCurrentHeight() * MR::UI::scale();
    const float sceneWidth = (float)getSceneSize().x;

    for ( auto& vp : viewer->viewport_list )
    {
        MR::Viewport::ViewportRectangle rect = vp.getViewportRect();

        auto widthRect = MR::width( rect );
        auto heightRect = MR::height( rect );

        // -2 - buffer pixel
        rect.min.x =
            ( rect.min.x - viewportsBounds.min.x ) / minMaxDiff.x * ( width - ( sceneWidth - 2 ) ) + sceneWidth;
        rect.min.y = ( rect.min.y - viewportsBounds.min.y ) / minMaxDiff.y *
                ( height - ( topPanelHeightScaled + bottomPanelHeight - 2 ) ) +
            bottomPanelHeight;
        rect.max.x = rect.min.x + widthRect / minMaxDiff.x * ( width - ( sceneWidth - 2 ) );
        rect.max.y =
            rect.min.y + heightRect / minMaxDiff.y * ( height - ( topPanelHeightScaled + bottomPanelHeight - 2 ) );

        if ( MR::width( rect ) <= 0 || MR::height( rect ) <= 0 )
            continue;
        vp.setViewportRect( rect );
        vp.setAxesPos( AxesCubeOffsetX, AxesCubeOffsetY );
    }

    bottomPanelController_->handleResize( sceneWidth, (float)width - sceneWidth, (float)height );
}

ViewerSetup::ViewerSetup(
    const std::string& appVersion, const std::string& codeBase, int argc, char** argv, const bool drawsStart )
  : appVersion_( appVersion ), codeBase_( codeBase ), drawsStart_( drawsStart )
{
    // whitelist is honored for -revisionUid only; the plugin that opens cases takes the request from the store
    if ( auto request = CaseManagement::parseOpenCaseArgs( argc, argv );
         !request.caseCode.empty() || !request.allowedRevisionUids.empty() )
        CaseManagement::setOpenCaseRequest( std::move( request ) );
}

void ViewerSetup::setupBasePlugins( MR::Viewer* viewer ) const
{
    if ( GeometryDumper::dumpFolderDefined() )
    {
        Logs::setupConsoleLogLevel( spdlog::level::level_enum::trace );
    }

    // The steps of the workflow: first those that are no plugin, then the plugins that are still a step
    // themselves - the registry keeps whoever came first, so a step of its own wins over its dialog
    Workflow::registerDefaultSteps();
    PluginsManager::registerWorkflowStepsOfPlugins();

    // the screenshots a save asks for are taken of this scene; here at start, not by a static initializer, which the
    // one of CaseManagementSaveCase.cpp could run after and clear (SI-3884)
    CaseManagement::setPreviewsTaker( &PreviewScreenshots::captureForSave );

    // setup plugins
    assert( viewer );
    auto menu = std::make_shared<SmileInspectorApp::RibbonMenu>();
    menu->allowObjectsRemoval( false );
    viewer->setMenuPlugin( menu );

    MR::Locale::addDomain( SMILEINSPECTOR_I18N_DOMAIN );
}

void ViewerSetup::setupConfiguration( MR::Viewer* viewer ) const
{
    MR::ViewerSetup::setupConfiguration( viewer );

    // Suppress telemetry
    MR::CommandLoop::appendCommand(
        []() { MR::getViewerInstance().commandArgs.push_back( "-noTelemetry" ); },
        MR::CommandLoop::StartPosition::AfterWindowInit );
}

void ViewerSetup::setupSettingsManager( MR::Viewer* viewer, const std::string& appName, bool reset ) const
{
    if ( !viewer )
        MLHelpers::fatalError( "No viewer exists." );

    {
        const auto locale = std::setlocale( LC_ALL, nullptr );
        Logs::info( "Current locale: {}", locale ? locale : "unknown" );
    }

    Logs::info( "MacOS: {}", PlatformUI::isMac() ? "detected" : "not" );
    Logs::info( "Mouse: {}", PlatformUI::hasMouse() ? "detected" : "none" );
    Logs::info( "Application name: {}, version: {}", appName, appVersion_ );
    Logs::info( "Based on code: {}", codeBase_ );

    AppConfig::load( true );

#ifdef NDEBUG // only in release
    const auto logLevel = MLHelpers::getConfig<spdlog::level::level_enum, "technical.LogLevel">();
    Logs::setupConsoleLogLevel( logLevel );
#endif

    // at this moment ImGuiMenu still not calculated DPI scaling, thus, have to obtain it manually
    float dpiScale = 1.f;
    if ( const auto& menu = MR::Viewer::instance()->getMenuPluginAs<MR::RibbonMenu>() )
    {
#ifdef __APPLE__
        dpiScale = menu->pixelRatio();
#else
        dpiScale = menu->hidpiScaling() / menu->pixelRatio();
#endif
    }

    const int minWidth = (int)( dpiScale * 640 );
    const int minHeight = (int)( dpiScale * 480 );

    auto& config = MR::Config::instance();
    config.reset( appName );
    if ( reset )
    {
        // clears content
        config.fromJson( Json::Value() );
        // save existing config(cleared) to old filename(set on first call of cfg.reset(appName))
        // set new filename(same as old)
        // reads config(cleared) from it
        config.reset( appName );
    }

    config.setBool( cOrthographicViewConfigKey, true );

    // TODO: get all these default settings directly from the SmileInspector GeneralConfig.json
    if ( !config.hasBool( cMainWindowMaximizedConfigKey ) )
        config.setBool( cMainWindowMaximizedConfigKey, true );

    if ( !config.hasJsonValue( cSceneControlsConfigKey ) )
    {
        // EK: RMB translation with touchpad might be bad on macOS before weird scene jumping bug MeshLib fix #6224
        // also, the default translation control key might be changed in the future, so we initialize it explicitly

        const auto rotation = MLHelpers::getConfig<MR::MouseButton, "technical.MouseController.defaultRotation">();
        const auto transaltion =
            MLHelpers::getConfig<MR::MouseButton, "technical.MouseController.defaultTranslation">();

        Json::Value sceneControls;
        for ( const auto& [mode, control] : PlatformUI::getMouseModeToControlsMap( rotation, transaltion ) )
        {
            if ( mode != MR::MouseMode::None )
                sceneControls[MR::getMouseModeString( mode )] = MR::MouseController::mouseAndModToKey( control );
        }
        config.setJsonValue( cSceneControlsConfigKey, sceneControls );
    }

    if ( !config.hasJsonValue( cScrollForceConfigKey ) )
    {
        const float scrollForce =
#ifdef __EMSCRIPTEN__
            0.7f;
#else
            1.f;
#endif
        config.setJsonValue( cScrollForceConfigKey, scrollForce );
    }

    MR::Vector2i size = config.getVector2i( cMainWindowSizeConfigKey, { minWidth, minHeight } );
    size.x = std::max( minWidth, size.x );
    size.y = std::max( minHeight, size.y );
    config.setVector2i( cMainWindowSizeConfigKey, size );

    // reset left window
    {
        if ( const auto sceneListWidget = SceneListWidget::instance() )
        {
            MR::Vector2i defaultLeftWindowSize = { 310, 0 };
            if ( const auto ribbonMenu = MR::Viewer::instance()->getMenuPluginAs<MR::RibbonMenu>() )
            {
                defaultLeftWindowSize = ribbonMenu->getSceneSize();
            }

            auto leftWindowSize = config.getVector2i( cRibbonLeftWindowSizeConfigKey, defaultLeftWindowSize );
            sceneListWidget->saveSceneSize( leftWindowSize );
        }
        config.setVector2i( cRibbonLeftWindowSizeConfigKey, { 0, 0 } );
    }

    Application::createAppFolders();
    sMountAppDataFolder();
    claimExportCache();

    // before the sign-in, after which the configuration is fetched: what is fetched comes back to the viewer
    TaskManager::instance().setMainThread( Threading::MainThread::viewer() );
    Libraries::setMainThread( Threading::MainThread::viewer() );
    ConfigServiceSync::instance().setMainThread( Threading::MainThread::viewer() );
    // the files of the look are registered before the sync starts; a console run fetches the account's config alone
    if ( auto* preloadPlugin = PreloadPlugin::instance(); preloadPlugin && drawsStart_ )
        preloadPlugin->start();
    // the account's configuration is fetched on the token: listened for before any token can come, a handed over one
    // included
    ConfigServiceSync::instance().start();

    // before first instance(), which reads saved token: token saved in between would reach neither
#if defined( _WIN32 ) && !defined( VIEWER_ONLY )
    WebServices::runDeepLinkListener( sAcceptHandedOverToken, sBringWindowToFront );
#elif defined( __APPLE__ ) && !defined( VIEWER_ONLY )
    WebServices::runDeepLinkListener( sAcceptHandedOverToken, sBringWindowToFront, sTellLinkNeedsNewerVersion );
#endif
#if defined( _WIN32 ) && !defined( VIEWER_ONLY )
    sMarkOpenCaseForLinks();
#endif
    // listens before the sign-in starts: the token it waits for comes from it
    WebServices::WebLogService::instance().setMainThread( Threading::MainThread::viewer() );
    WebServices::WebAuthorization::instance().setMainThread( Threading::MainThread::viewer() );
    // with a session handed over before the start, a console run's, the saved token is not tried at all
    WebServices::WebAuthorization::instance().startAuthorization();

    auto settingsPlugin = ViewerSettingsPlugin::instance();
    if ( settingsPlugin )
    {
        settingsPlugin->readUserRestrictionsPresets();
    }
    ViewerSettings::applyStoredToothIdFormat();
    ViewerSettings::applyStoredToothAxes();

    config.setJsonValue( "codeBase", codeBase_ );

    if ( !viewer->windowTitle )
        viewer->windowTitle = std::make_shared<MR::ViewerTitle>();
    viewer->windowTitle->setAppName( appName );
    viewer->windowTitle->setVersion( appVersion_ );

    auto manager = std::make_unique<SmileInspectorApp::ViewerSettingsManager>();
    viewer->setViewportSettingsManager( std::move( manager ) );
}

void ViewerSetup::setupExtendedLibraries() const
{
    // Not MR::ViewerSetup::setupExtendedLibraries(), which loads every library a .ui.json beside it names; only
    // MRCommonPlugins, whose items - Undo, Redo, the viewport layouts - the ribbon here draws. Linked only by chance
    // today, through one call it imports, so it is loaded by name; one already loaded only gets another reference. In
    // wasm it is linked whole
#ifdef _WIN32
    const auto path = MR::SystemPath::getPluginsDirectory() / "MRCommonPlugins.dll";
    if ( LoadLibraryW( path.wstring().c_str() ) )
        Logs::info( "Loaded {}", PathUtils::pathToString( path ) );
    else
        Logs::error( "Cannot load {}: {}", PathUtils::pathToString( path ), GetLastError() );
#endif
}

void ViewerSettingsManager::resetSettings( MR::Viewer& viewer )
{
    MR::ViewerSettingsManager::resetSettings( viewer );
    setupTheme_();
}

void ViewerSettingsManager::setupTheme_()
{
    AppTheme::load();
}

static void windowIconifyCallback( GLFWwindow* /*window*/, int iconified )
{
    if ( iconified )
    {
        Logs::info( "[ViewportHook] Main window minimized :: minimizing viewports" );
        MultiViewport::minimizeAll();
    }
    else
    {
        Logs::info( "[ViewportHook] Main window restored :: restoring viewports" );
        MultiViewport::restoreAll();
        // a layout change while minimized left the menu's pixel ratio at 0/0, and a restore does not rescale by itself
        if ( const auto menu = MR::getViewerInstance().getMenuPlugin() )
            menu->updateScaling();
    }
}

void ViewerSettingsManager::setDepthPeelPassesFromConfig_( MR::Viewer& viewer )
{
    viewer.setDepthPeelNumPasses( MLHelpers::getConfig<int, "technical.DepthPeelPassesForWholeScene">() );
}

void ViewerSettingsManager::loadSettings( MR::Viewer& viewer )
{
    MR::ViewerSettingsManager::loadSettings( viewer );

    // With the Config Service off nothing brands ours: it is set here, before the window appears and the splash goes,
    // not in a command after them. With the service on, ConfigServiceSync applies it with the account's over it
    if ( !WebServices::isWebConfigurationServiceEnabled() )
        setupTheme_();

    AppStatePlugin::setupLocaleAndRecalcItemSizes();

    // Install ImGui viewport hooks after backend init. These manage native window handles (glfwGetWin32Window etc.),
    // so they are meaningless and crash in headless NoWindow mode where viewer.window is null.
    if ( viewer.window )
    {
        MultiViewport::installHooks();
        MultiViewport::installMainWindowHook();
    }

    // we always want to turn Roll-control off by default
    if ( auto maybeControlKey = viewer.mouseController().findControlByMode( MR::MouseMode::Roll ) )
    {
        viewer.mouseController().setMouseControl( maybeControlKey.value(), MR::MouseMode::None );
    }

    // an account's config arrives after sign-in, so the count is taken again once it is there
    configChangedEventHandler_ =
        DataModel::onConfigParamsChanged( [&viewer]() { setDepthPeelPassesFromConfig_( viewer ); } );

    MR::CommandLoop::appendCommand(
        [&]()
        {
            viewer.viewport().showAxes( isShowViewportAxes() );
            setDepthPeelPassesFromConfig_( viewer );

            if ( viewer.window )
            {
                glfwSetWindowTitle( viewer.window, viewer.windowTitle->compose().c_str() );
                // the icon of the executable, whatever the Config Service sends: none is set otherwise
                AppTheme::setWindowIcon( static_cast<AppTheme::IconID>( IDI_ICON1 ) );
                glfwSetWindowIconifyCallback( viewer.window, windowIconifyCallback );
                Logs::info( "[ViewportHook] Iconify callback installed" );
            }

            if ( auto tcw = MR::Viewer::instanceRef().getPluginInstance<MR::SaveOnClosePlugin>() )
                tcw->shutdown();

            auto customizePlugin = []( auto plugin, auto customAction, const std::string& pluginName )
            {
                if ( !plugin )
                {
                    Logs::error( "{} callback customization failed", pluginName );
                }
                else
                {
                    customAction( plugin );
                }
            };

            // Setup customizations for 4-view and 6-view plugins
            {
                auto setCustomUpdateViewports = []( auto customUpdateViewports )
                {
                    return [customUpdateViewports]( auto plugin )
                    {
                        if ( plugin )
                            plugin->setCustomUpdateViewports( customUpdateViewports );
                    };
                };

                const auto plugin1view = std::dynamic_pointer_cast<MR::SetViewportConfigPresetMenuItem>(
                    MR::RibbonSchemaHolder::schema().items["Single Viewport"].item );
                const auto plugin2vertView = std::dynamic_pointer_cast<MR::SetViewportConfigPresetMenuItem>(
                    MR::RibbonSchemaHolder::schema().items["Vertical Viewports"].item );
                const auto plugin2horView = std::dynamic_pointer_cast<MR::SetViewportConfigPresetMenuItem>(
                    MR::RibbonSchemaHolder::schema().items["Horizontal Viewports"].item );
                const auto plugin4view = std::dynamic_pointer_cast<MR::SetViewportConfigPresetMenuItem>(
                    MR::RibbonSchemaHolder::schema().items["Quad Viewports"].item );
                const auto plugin6view = std::dynamic_pointer_cast<MR::SetViewportConfigPresetMenuItem>(
                    MR::RibbonSchemaHolder::schema().items["Hex Viewports"].item );

                customizePlugin( plugin1view, setCustomUpdateViewports( singleViewCallback ), "Single View" );
                customizePlugin(
                    plugin2vertView, setCustomUpdateViewports( doubleVerticalViewCallback ), "Vertical View" );
                customizePlugin(
                    plugin2horView, setCustomUpdateViewports( doubleHorizontalViewCallback ), "Horizontal View" );
                customizePlugin( plugin4view, setCustomUpdateViewports( fourViewCallback ), "Quad View" );
                customizePlugin( plugin6view, setCustomUpdateViewports( hexViewCallback ), "Hex View" );

                auto* bottomPanel = BottomPanelController::instance();
                if ( bottomPanel )
                    bottomPanel->init();

                auto smileMenu = std::dynamic_pointer_cast<SmileInspectorApp::RibbonMenu>( viewer.getMenuPlugin() );
                if ( smileMenu )
                {
                    smileMenu->getRibbonNotifier().defaultNotificationLifeTimeSeconds = 2.f;
                    smileMenu->updateViewportSize();
                    smileMenu->getToolbar().setMaxItemCount( 18 );
                    smileMenu->getToolbar().resetItemsList();

                    if ( bottomPanel )
                        bottomPanel->setResizeCallback( [smileMenu]() { smileMenu->updateViewportSize(); } );
                }
            }

            // customizations for section tool
            {
                // Object Section plugin shows section not only for selected objects
                const auto pluginSection = ObjectSection::SectionPlugin::instance();
                if ( !pluginSection )
                {
                    Logs::error( "Object Section plugin customization failed" );
                }
                else
                {
                    pluginSection->showSelectedOnlyInSectionWindow( false );
                }
            }

            auto ioItem = MR::RibbonSchemaHolder::schema().items.find( "Open files" );
            if ( ioItem != MR::RibbonSchemaHolder::schema().items.end() )
            {
                auto ioListener = std::dynamic_pointer_cast<MR::OpenFilesMenuItem>( ioItem->second.item );
                if ( ioListener )
                    ioListener->disconnect();
            }

            auto disableButtomItemPerViewport = []( const std::string& pluginName )
            {
                auto pluginItem = MR::RibbonSchemaHolder::schema().items.find( pluginName );
                if ( pluginItem != MR::RibbonSchemaHolder::schema().items.end() )
                {
                    auto enabledInViewport =
                        std::dynamic_pointer_cast<MR::ItemEnabledPerViewport>( pluginItem->second.item );
                    if ( enabledInViewport )
                        enabledInViewport->setEnabledViewports( {} );
                }
            };

            disableButtomItemPerViewport( "Toggle Projection Mode" );
            disableButtomItemPerViewport( "Show_Hide Global Basis" );
        } );
}

void ViewerSettingsManager::saveSettings( const MR::Viewer& viewer )
{
    MR::ViewerSettingsManager::saveSettings( viewer );
    if ( const auto sceneListWidget = SceneListWidget::instance(); !sceneListWidget->isActive() )
    {
        auto& cfg = MR::Config::instance();
        cfg.setVector2i( cRibbonLeftWindowSizeConfigKey, sceneListWidget->getSavedSceneSize() );
    }
    MR::Config::instance().writeToFile();
}

class ShowStatisticPlugin : public MR::RibbonMenuItem
{
public:
    ShowStatisticPlugin() : RibbonMenuItem( "Toggle statistic" ) { showStatisticInstance = this; }
    ~ShowStatisticPlugin() override { showStatisticInstance = nullptr; }

    static ShowStatisticPlugin* instance() { return showStatisticInstance; }

    bool action() override
    {
        if ( auto ribbonMenu = MR::Viewer::instance()->getMenuPluginAs<SmileInspectorApp::RibbonMenu>() )
        {
            ribbonMenu->toggleInfoDialog();
        }
        return true;
    }
    std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override { return ""; };
    bool blocking() const override { return false; }
};
MR_REGISTER_RIBBON_ITEM( ShowStatisticPlugin )

} // namespace SmileInspectorApp
