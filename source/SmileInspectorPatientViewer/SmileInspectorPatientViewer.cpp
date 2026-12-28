#include "SmileInspectorPatientViewer.h"

#include "SmileInspectorViewerAppVersion.h"

#include "SmileInspectorPatientViewerPlugins/InitialFinal.h"
#include "SmileInspectorPatientViewerPlugins/RegisterShortcuts.h"

#ifndef EMSCRIPTEN
#include "SmileInspectorCommonPlugins/BottomPanelController.h"
#include "SmileInspectorCommonPlugins/ShortcutsCommands.h"
#include "SmileInspectorCommonPlugins/ShortcutsUtils.h"
#endif

#include "SmileInspectorBasicUtils/AppTheme.h"
#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/ColorPalette.h"
#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagementOpenRequest.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/L10nDictionary.h"
#include "DataModelUtils/WebServices/ConfigurationService.h"

#include "Settings/AppConfig.h"

#include "MRMesh/MRConfig.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRSaveOnClose.h"
#include "MRViewer/MRSceneCache.h"
#include "MRViewer/MRToolbar.h"
#include "MRViewer/MRViewerTitle.h"
#include "MRViewer/MRViewportCornerController.h"

#include <GLFW/glfw3.h>

#ifdef EMSCRIPTEN
#include <emscripten/emscripten.h>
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

// Ribbon

void RibbonMenu::init( MR::Viewer* _viewer )
{
    // MeshLib default:
    //        MR::SystemPath::getFontsDirectory() / "NotoSans-Regular.ttf",
    //        MR::SystemPath::getFontsDirectory() / "NotoSansCJK-Regular.ttc",
    //        MR::SystemPath::getFontsDirectory() / "NotoSans-SemiBold.ttf",
    //        MR::SystemPath::getFontsDirectory() / "NotoSansMono-Regular.ttf",
    //        MR::SystemPath::getFontsDirectory() / "fa-solid-900.ttf",
    // override fonts
    // built-in only: interface fonts load before the account's arrive, so they would differ by platform and run
    const auto font = []( const char* name )
    {
        return Utils::Platform::findFontFile( name, Utils::Platform::FontSource::BuiltIn );
    };
    // a single regular face for every slot: the patient viewer prints no tooth number, so no Palmer
    const MR::RibbonFontManager::FontFilePaths fontPaths = {
        font( "NotoSans-Regular.ttf" ), font( "NotoSans-Regular.ttf" ), font( "NotoSans-Regular.ttf" ),
        font( "NotoSans-Regular.ttf" ), font( "NotoSans-Regular.ttf" ),
    };
    getFontManager().setNewFontPaths( fontPaths );

    i18n::init(); // SP::here is the place to init i18n with user/customer specific dictionary
    // PluginsManager::setPluginsManagerInstance( PluginsManager::getPluginsManagerInstance() );

    MR::RibbonMenu::init( _viewer );
#ifndef EMSCRIPTEN
    bottomPanelController_ = std::make_unique<BottomPanelController>();
#endif

    {
        auto uiConfig = getMenuUIConfig();
        // TODO: get from config
        uiConfig.topLayout = MR::RibbonTopPanelLayoutMode::None;
        uiConfig.drawToolbar = false;
        uiConfig.drawScenePanel = false;
        uiConfig.drawSearchBar = false;
        uiConfig.drawViewportTags = false;
        uiConfig.drawNotifications = false;
        uiConfig.drawSearchBar = false;
        this->setMenuUIConfig( uiConfig );
    }

    // HelpersUI::StyleManager::instance().initStyles();

    // themeChangedEventHandler_ = MR::ColorTheme::instance().onChanged( [this]() { fixImGuiStyle_(); } );
}

void RibbonMenu::drawAdditionalWindows()
{
    MR::RibbonMenu::drawAdditionalWindows();

    // the base calls draw_helpers (MR::showModal message included) only with the top or scene panel, both hidden here
    const auto& uiConfig = getMenuUIConfig();
    if ( uiConfig.topLayout == MR::RibbonTopPanelLayoutMode::None && !uiConfig.drawScenePanel )
        draw_helpers();
}

void RibbonMenu::updateViewportSize()
{
    fixViewportsSize_( MR::getViewerInstance().framebufferSize.x, MR::getViewerInstance().framebufferSize.y );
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

    const ImVec4 sliderGrabColor = accent;
    const ImVec4 sliderGrabActiveColor = accentAt( 204 );
    const ImVec4 checkMarkColor = accent;

    style.Colors[ImGuiCol_SliderGrab] = sliderGrabColor;
    style.Colors[ImGuiCol_SliderGrabActive] = sliderGrabActiveColor;
    style.Colors[ImGuiCol_CheckMark] = checkMarkColor;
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

void RibbonMenu::drawShortcutsWindow_()
{
#ifndef EMSCRIPTEN
    if ( !shortcutManager_ )
    {
        assert( false );
        return;
    }
    shortcutManager_->drawWindow();
#endif
}

#ifndef EMSCRIPTEN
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
    else
    {
        Logs::error( "Ribbon item not found: {}", itemName );
    }
}
#endif

void RibbonMenu::setupShortcuts_()
{
#ifndef EMSCRIPTEN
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
#endif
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

    bool isViewportRefitNeeded = DataModel::isCaseOpened();

    const float sceneWidth = (float)getSceneSize().x;
    {
#ifndef EMSCRIPTEN
        auto bottomPanelHeight = bottomPanelController_->getFixedPanelHeight();
#else
        float bottomPanelHeight = 0.f;
#endif

        auto viewportsBounds = viewer->getViewportsBounds();
        auto minMaxDiff = viewportsBounds.max - viewportsBounds.min;

        // update scene viewports
        const float topPanelHeightScaled = ( this->getMenuUIConfig().topLayout == MR::RibbonTopPanelLayoutMode::None )
            ? 0
            : this->getTopPanelCurrentHeight() * MR::UI::scale();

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
    }

    {
        const auto bounds = MR::getViewerInstance().getViewportsBounds();
        if ( ( InitialFinal::instance().getViewportsType() == InitialFinal::ViewportsType::Horizontal &&
               MR::width( bounds ) > MR::height( bounds ) ) )
        {
            InitialFinal::instance().switchType( InitialFinal::ViewportsType::Vertical );
            isViewportRefitNeeded = false; // switchType already refits viewports
        }
        else if (
            InitialFinal::instance().getViewportsType() == InitialFinal::ViewportsType::Vertical &&
            MR::width( bounds ) < MR::height( bounds ) )
        {
            InitialFinal::instance().switchType( InitialFinal::ViewportsType::Horizontal );
            isViewportRefitNeeded = false; // switchType already refits viewports
        }
    }

    if ( isViewportRefitNeeded )
    {
        for ( const auto& viewport : viewer->viewport_list )
        {
            viewer->viewport( viewport.id )
                .preciseFitDataToScreenBorder(
                    { CameraUtils::defaultCameraFitScale(), false, MR::FitMode::SelectableObjects } );
        }
    }
#ifndef EMSCRIPTEN
    bottomPanelController_->handleResize( sceneWidth, (float)width - sceneWidth, (float)height );
#endif
}

ViewerSetup::ViewerSetup( const std::string& appVersion, const std::string& codeBase, int argc, char** argv )
  : appVersion_( appVersion ), codeBase_( codeBase )
{
    // the same request the page query carries in wasm, where the token comes under the name "ref"; OpenCase
    // takes it from the store
    if ( auto request = CaseManagement::parseOpenCaseArgs( argc, argv ); !request.caseCode.empty() )
        CaseManagement::setOpenCaseRequest( std::move( request ) );
}

void ViewerSetup::setupBasePlugins( MR::Viewer* viewer ) const
{
    // setup plugins
    assert( viewer );
    auto menu = std::make_shared<SmileInspectorViewer::RibbonMenu>();
    menu->allowObjectsRemoval( false );
    viewer->setMenuPlugin( menu );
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

    AppConfig::load( true, true );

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
        config.setVector2i( cRibbonLeftWindowSizeConfigKey, { 0, 0 } );
    }

    Application::createAppFolders();
    sMountAppTempFolder();

    if ( !viewer->windowTitle )
        viewer->windowTitle = std::make_shared<MR::ViewerTitle>();
    viewer->windowTitle->setAppName( appName );
    viewer->windowTitle->setVersion( appVersion_ );

    auto manager = std::make_unique<SmileInspectorViewer::ViewerSettingsManager>();
    viewer->setViewportSettingsManager( std::move( manager ) );
}

void ViewerSetup::setupExtendedLibraries() const
{
    // EK: intentionally empty to avoid invocation of MR::ViewerSetup::setupExtendedLibraries()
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

void ViewerSettingsManager::loadSettings( MR::Viewer& viewer )
{
    MR::ViewerSettingsManager::loadSettings( viewer );

    // we always want to turn Roll-control off by default
    if ( auto maybeControlKey = viewer.mouseController().findControlByMode( MR::MouseMode::Roll ) )
    {
        viewer.mouseController().setMouseControl( maybeControlKey.value(), MR::MouseMode::None );
    }

    // do not show corner basis cube
    MR::getViewerInstance().basisViewController.reset();

    MR::CommandLoop::appendCommand(
        [&]()
        {
            viewer.viewport().showAxes( false );

            glfwSetWindowTitle( viewer.window, viewer.windowTitle->compose().c_str() );
            if ( auto tcw = MR::Viewer::instanceRef().getPluginInstance<MR::SaveOnClosePlugin>() )
                tcw->shutdown();

            // setup theme
            if ( !WebServices::isWebConfigurationServiceEnabled() )
                setupTheme_();

            // Setup customizations for 4-view and 6-view plugins
            {
#ifndef EMSCRIPTEN
                auto* bottomPanel = BottomPanelController::instance();
                if ( bottomPanel )
                    bottomPanel->init();
#endif
                auto smileMenu = std::dynamic_pointer_cast<SmileInspectorViewer::RibbonMenu>( viewer.getMenuPlugin() );
                if ( smileMenu )
                {
                    smileMenu->getRibbonNotifier().defaultNotificationLifeTimeSeconds = 2.f;
                    smileMenu->updateViewportSize();
                    smileMenu->getToolbar().setMaxItemCount( 18 );
                    smileMenu->getToolbar().resetItemsList();
#ifndef EMSCRIPTEN
                    if ( bottomPanel )
                        bottomPanel->setResizeCallback( [smileMenu]() { smileMenu->updateViewportSize(); } );
#endif
                }
            }
        } );
}

void ViewerSettingsManager::saveSettings( const MR::Viewer& viewer )
{
    MR::ViewerSettingsManager::saveSettings( viewer );
    MR::Config::instance().writeToFile();
}

} // namespace SmileInspectorViewer
