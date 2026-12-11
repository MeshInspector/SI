#include "SmileInspectorViewerInit.h"

#include "SmileInspectorViewerAppVersion.h"

#include "SmileInspectorViewerPlugins/PluginsManager.h"
#include "SmileInspectorViewerPlugins/RegisterShortcuts.h"

#include "SmileInspectorCommonPlugins/AppStatePlugin.h"
#include "SmileInspectorCommonPlugins/BottomPanelController.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/PreloadPlugin.h"
#include "SmileInspectorCommonPlugins/ProductDescriptionLabel.h"
#include "SmileInspectorCommonPlugins/SceneListWidget.h"
#include "SmileInspectorCommonPlugins/ShortcutManager.h"
#include "SmileInspectorCommonPlugins/ShortcutsCommands.h"
#include "SmileInspectorCommonPlugins/ShortcutsUtils.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UpdateRibbonMenu.h"
#include "SmileInspectorCommonPlugins/ViewerSettingsPlugin.h"

#include "SmileInspectorBasicUtils/AppTheme.h"
#include "SmileInspectorBasicUtils/ColorPalette.h"
#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagementOpenRequest.h"
#include "DataModelUtils/ConfigServiceSync.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/L10nDictionary.h"
#include "DataModelUtils/LibrariesManager.h"
#include "DataModelUtils/TaskManager.h"
#include "DataModelUtils/WebServices/ConfigurationService.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"
#include "DataModelUtils/WebServices/WebLogService.h"

#include "Settings/AppConfig.h"
#include "Utils/StringUtils.h"

#include "MRCommonPlugins/ViewerButtons/MRIOFilesMenuItems.h"
#include "MRCommonPlugins/ViewerButtons/MRSceneControlMenuItems.h"

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRSystemPath.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRItemEnabledPerViewport.h"
#include "MRViewer/MRLocale.h"
#include "MRViewer/MRSaveOnClose.h"
#include "MRViewer/MRSceneCache.h"
#include "MRViewer/MRToolbar.h"
#include "MRViewer/MRViewerTitle.h"
#include "MRViewer/MRViewportCornerController.h"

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

void sMountAppTempFolder()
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

} // namespace

namespace SmileInspectorViewer
{

static ShowStatisticPlugin* showStatisticInstance{ nullptr };

// Ribbon

#define DEV_TOOTLS // EK: typo!!

void RibbonMenu::init( MR::Viewer* _viewer )
{
    //  MeshLib default:
    //         MR::SystemPath::getFontsDirectory() / "NotoSans-Regular.ttf",
    //         MR::SystemPath::getFontsDirectory() / "NotoSansCJK-Regular.ttc",
    //         MR::SystemPath::getFontsDirectory() / "NotoSans-SemiBold.ttf",
    //         MR::SystemPath::getFontsDirectory() / "NotoSansMono-Regular.ttf",
    //         MR::SystemPath::getFontsDirectory() / "fa-solid-900.ttf",

    // built-in only: interface fonts load before the account's arrive, so they would differ by platform and run
    const auto font = []( const char8_t* name )
    {
        return Utils::Platform::findFontFile( name, Utils::Platform::FontSource::BuiltIn );
    };
    // the Palmer glyphs are in both of our files: Regular is merged into the regular fonts, SemiBold is a base
    MR::RibbonFontManager::FontFilePaths fontPaths = {
        font( u8"SmileInspectorPalmer.ttf" ),
        font( u8"NotoSans-Regular.ttf" ),
        font( u8"SmileInspectorPalmerSemiBold.ttf" ),
        font( u8"NotoSansMono-Regular.ttf" ),
        font( u8"fa-solid-900.ttf" ),
    };
    getFontManager().setNewFontPaths( fontPaths );

    i18n::init(); // SP::here is the place to init i18n with user/customer specific dictionary
    PluginsManager::setPluginsManagerInstance( PluginsManager::getPluginsManagerInstance() );

    MR::RibbonMenu::init( _viewer );
    bottomPanelController_ = std::make_unique<BottomPanelController>();

    if ( const auto sceneListWidget = SceneListWidget::instance() )
    {
        sceneListWidget->initialize();
    }

    {
        auto uiConfig = getMenuUIConfig();
        // TODO: get from config
        uiConfig.topLayout = MR::RibbonTopPanelLayoutMode::None;
        uiConfig.drawToolbar = false;
        uiConfig.drawScenePanel = false;
        uiConfig.drawSearchBar = false;
        uiConfig.drawViewportTags = false;
        this->setMenuUIConfig( uiConfig );
    }

    HelpersUI::StyleManager::instance().initStyles();

    themeChangedEventHandler_ = MR::ColorTheme::instance().onChanged( [this]() { fixImGuiStyle_(); } );
    configChangedEventHandler_ = DataModel::onConfigParamsChanged( [this]() { fixImGuiStyle_(); } );
}

void RibbonMenu::drawAdditionalWindows()
{
    const auto& uiConfig = getMenuUIConfig();

    // EK: no need in calling drawTopPanel_()

    drawActiveBlockingDialog_();
    drawActiveNonBlockingDialogs_();

    // drawScenePanel is off here, so the scene tree of the "Scene List" button is drawn by hand while it is on
    if ( const auto sceneListWidget = SceneListWidget::instance(); sceneListWidget && sceneListWidget->isActive() )
        drawRibbonSceneList_();

    if ( uiConfig.drawViewportTags )
        drawRibbonViewportsLabels_();

    if ( uiConfig.drawNotifications )
        drawNotifications_();

    prevFrameSelectedObjectsCache_ =
        MR::SceneCache::getAllObjects<const MR::Object, MR::ObjectSelectivityType::Selected>();

    if ( showShortcuts_ )
    {
        drawShortcutsWindow_();
    }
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

void RibbonMenu::drawRibbonViewportsLabels_()
{
    if ( isShowViewportLabels() )
    {
        MR::RibbonMenu::drawRibbonViewportsLabels_();
    }
    drawProductDescriptionLabel();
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
    const float topPanelHeightScaled = ( this->getMenuUIConfig().topLayout == MR::RibbonTopPanelLayoutMode::None )
        ? 0
        : this->getTopPanelCurrentHeight() * MR::UI::scale();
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

ViewerSetup::ViewerSetup( const std::string& appVersion, const std::string& codeBase, int argc, char** argv )
  : appVersion_( appVersion ), codeBase_( codeBase ),
    openCaseRequest_( CaseManagement::parseOpenCaseArgs( argc, argv ) )
{}

void ViewerSetup::setupBasePlugins( MR::Viewer* viewer ) const
{
    // setup plugins
    assert( viewer );
    auto menu = std::make_shared<SmileInspectorViewer::RibbonMenu>();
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

    // Once the application has its name: the request wakes the prefetch of the case, which asks WebAuthorization, and
    // that reads the saved token from the folder of the application - without the name, %APPDATA% itself. Whitelist is
    // honored for -revisionUid only; the plugin that opens cases takes the request from the store
    if ( !openCaseRequest_.caseCode.empty() || !openCaseRequest_.allowedRevisionUids.empty() )
        CaseManagement::setOpenCaseRequest( openCaseRequest_ );

    config.setBool( cOrthographicViewConfigKey, true );

    // TODO: get all these default settings directly from the SmileInspector GeneralConfig.json
    if ( !config.hasBool( cMainWindowMaximizedConfigKey ) )
        config.setBool( cMainWindowMaximizedConfigKey, true );

    {
        // EK: RMB translation with touchpad might be bad on macOS before weird scene jumping bug MeshLib fix #6224
        // also, the default translation control key might be changed in the future, so we initialize it explicitly

        auto rotation = MLHelpers::getConfig<MR::MouseButton, "technical.MouseController.defaultRotation">();
        auto translation = MLHelpers::getConfig<MR::MouseButton, "technical.MouseController.defaultTranslation">();

        if ( !PlatformUI::hasMouse() ) // override for support touch screen
        {
            rotation = MR::MouseButton::Left;
            translation = MR::MouseButton::Right;
        }

        Json::Value sceneControls;
        for ( const auto& [mode, control] : PlatformUI::getMouseModeToControlsMap( rotation, translation ) )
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
    sMountAppTempFolder();

    // before the sign-in, after which the configuration is fetched: what is fetched comes back to the viewer
    TaskManager::instance().setMainThread( Threading::MainThread::viewer() );
    Libraries::setMainThread( Threading::MainThread::viewer() );
    ConfigServiceSync::instance().setMainThread( Threading::MainThread::viewer() );
    // the files of the look are registered before the sync starts
    if ( auto* preloadPlugin = PreloadPlugin::instance() )
        preloadPlugin->start();
    // the account's configuration is fetched on the token: listened for before the sign-in starts
    ConfigServiceSync::instance().start();
    // listens before the sign-in starts: the token it waits for comes from it
    WebServices::WebLogService::instance().setMainThread( Threading::MainThread::viewer() );
    WebServices::WebAuthorization::instance().setMainThread( Threading::MainThread::viewer() );
    WebServices::WebAuthorization::instance().runAuthorizationTask();

    auto settingsPlugin = ViewerSettingsPlugin::instance();
    if ( settingsPlugin )
    {
        settingsPlugin->readUserRestrictionsPresets();
    }
    ViewerSettings::applyStoredToothIdFormat();
    ViewerSettings::applyStoredToothAxes();

    if ( !viewer->windowTitle )
        viewer->windowTitle = std::make_shared<MR::ViewerTitle>();
    viewer->windowTitle->setAppName( appName );
    viewer->windowTitle->setVersion( appVersion_ );

    auto manager = std::make_unique<SmileInspectorViewer::ViewerSettingsManager>();
    viewer->setViewportSettingsManager( std::move( manager ) );
}

void ViewerSetup::setupExtendedLibraries() const
{
    // Not MR::ViewerSetup::setupExtendedLibraries(), which loads every library a .ui.json beside it names; only
    // MRCommonPlugins, whose items - Undo, Redo, the viewport layouts - the panels here draw. Nothing of the viewer
    // links it, so Windows would never load it. In wasm it is linked whole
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
    // the tab keeps the neutral favicon until PreloadPlugin brings the mark of the account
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

    // we always want to turn Roll-control off by default
    if ( auto maybeControlKey = viewer.mouseController().findControlByMode( MR::MouseMode::Roll ) )
    {
        viewer.mouseController().setMouseControl( maybeControlKey.value(), MR::MouseMode::None );
    }

    // do not show corner basis cube
    MR::getViewerInstance().basisViewController.reset();

    // an account's config arrives after sign-in, so the count is taken again once it is there
    configChangedEventHandler_ =
        DataModel::onConfigParamsChanged( [&viewer]() { setDepthPeelPassesFromConfig_( viewer ); } );

    MR::CommandLoop::appendCommand(
        [&]()
        {
            viewer.viewport().showAxes( isShowViewportAxes() );
            setDepthPeelPassesFromConfig_( viewer );

            glfwSetWindowTitle( viewer.window, viewer.windowTitle->compose().c_str() );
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

                auto smileMenu = std::dynamic_pointer_cast<SmileInspectorViewer::RibbonMenu>( viewer.getMenuPlugin() );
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
        if ( auto ribbonMenu = MR::Viewer::instance()->getMenuPluginAs<SmileInspectorViewer::RibbonMenu>() )
        {
            ribbonMenu->toggleInfoDialog();
        }
        return true;
    }
    std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override { return ""; };
    bool blocking() const override { return false; }
};
MR_REGISTER_RIBBON_ITEM( ShowStatisticPlugin )

} // namespace SmileInspectorViewer
