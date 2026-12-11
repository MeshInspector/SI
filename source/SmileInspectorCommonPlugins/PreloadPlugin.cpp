#include "PreloadPlugin.h"

#include "ShortcutManager.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIShowModal.h"
#include "UIStyleManager.h"
#include "UIUtils.h"

#include "SmileInspectorBasicUtils/AppTheme.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/ConfigServiceSync.h"
#include "DataModelUtils/WebServices/ConfigurationService.h"

#include "Settings/AppConfig.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRMesh/MRZip.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRRibbonIcons.h"

namespace
{

constexpr char OVERLAY_WINDOW_NAME[] = "PreloadOverlay";
constexpr char OVERLAY_POPUP_WINDOW_NAME[] = "PreloadOverlayPopup";

PreloadPlugin* sInstance = nullptr;

void sSetShortcutsEnabled( bool enabled )
{
    if ( const auto scm = Shortcuts::getShortcutManager() )
    {
        if ( scm->isEnabled() != enabled )
            scm->enable( enabled );
    }
}

// What the configuration service sends replaces the files SI::UI draws the logo from
constexpr const char* cSquareLogoResource = SI::UI::cLogoIcon;
constexpr const char* cWideLogoResource = SI::UI::cWideLogoIcon;

// The order the files of the look are fetched in, the highest first, after the account's config (106) that
// ConfigServiceSync registers: what the application is drawn with, the marks - optional, often not sent at all - last.
// It decides where the files are more than the tasks TaskManager keeps in work (the single threaded build, the
// desktop); the multithreaded wasm sends them all at once
constexpr int cThemePriority = 105;
constexpr int cIconsPriority = 104;
constexpr int cStylesPriority = 103;
constexpr int cSquareLogoPriority = 102;
constexpr int cWideLogoPriority = 101;

// The user resource folder holds only what the account sends, so each answer of the service replaces it whole: what
// the account no longer sends goes. Not in wasm, where that folder is the one our own resources live in.
void sClearUserResources()
{
#ifndef __EMSCRIPTEN__
    std::error_code ec;
    const auto folder = Utils::Platform::userResourceDir();
    for ( const auto& entry : std::filesystem::directory_iterator( folder, ec ) )
    {
        std::filesystem::remove_all( entry.path(), ec );
        if ( ec )
            Logs::error(
                "Remove {} failed: {}", PathUtils::pathToString( entry.path() ), MR::systemToUtf8( ec.message() ) );
    }
#endif
}

// What was drawn from the user resource folder is read again from it, the icon of the application included
void sReloadUserResources()
{
    MR::RibbonIcons::free();
    MR::RibbonIcons::load();
    // the svgs were read from these same folders and are held parsed and rasterized
    ImGuiHelpers::resetSVGCache();
    AppTheme::setApplicationIcon( AppTheme::iconFile() );
}

bool sApplyIcons( const std::filesystem::path& zipPath, const std::filesystem::path& tmpFolder )
{
    std::error_code ec;
    const auto tmpResourceFolder = tmpFolder / u8"resource";
    std::filesystem::create_directories( tmpResourceFolder, ec );
    if ( ec )
    {
        Logs::error(
            "Create temporary resource folder {} failed: {}", PathUtils::pathToString( tmpResourceFolder ),
            MR::systemToUtf8( ec.message() ) );
        return false;
    }

    const auto unzipRes = MR::decompressZip( zipPath, tmpResourceFolder );
    if ( !unzipRes )
    {
        Logs::error( "Failed to decompress zip: {}", PathUtils::pathToString( zipPath ) );
        return false;
    }

    // PS: we copy files to user writable directory
    // but in the Desktop apps we load only svg from this folder
    // todo: load other resources from user directory in Desktop
    sClearUserResources(); // unzipped first, so a broken archive leaves the folder as it was
    const auto resourceFolder = Utils::Platform::userResourceDir();
    std::filesystem::copy(
        tmpResourceFolder, resourceFolder,
        std::filesystem::copy_options::overwrite_existing | std::filesystem::copy_options::recursive, ec );
    if ( ec )
    {
        Logs::error(
            "Copy resources from {} to {} failed: {}", PathUtils::pathToString( tmpResourceFolder ),
            PathUtils::pathToString( resourceFolder ), MR::systemToUtf8( ec.message() ) );
        return false;
    }

    // the archive may carry the square mark too; a SquareLogo.svg of the account, if any, comes after it
    sReloadUserResources();
    return true;
}

// Into the user resource folder, which getSvgFileByNameFromResource reads before ours
void sApplyLogo( const std::filesystem::path& downloaded, const std::filesystem::path& name )
{
    std::error_code ec;
    const auto folder = Utils::Platform::userResourceDir() / u8"svg";
    std::filesystem::create_directories( folder, ec );
    if ( ec )
    {
        Logs::error( "Create {} failed: {}", PathUtils::pathToString( folder ), MR::systemToUtf8( ec.message() ) );
        return;
    }

    std::filesystem::copy_file( downloaded, folder / name, std::filesystem::copy_options::overwrite_existing, ec );
    if ( ec )
    {
        Logs::error(
            "Copy {} to {} failed: {}", PathUtils::pathToString( downloaded ), PathUtils::pathToString( folder / name ),
            MR::systemToUtf8( ec.message() ) );
        return;
    }

    // it may have been drawn already, from ours or from an earlier one of theirs
    ImGuiHelpers::resetSVGCache();

    // the square mark is the one that reads at the size of a tab icon; the wide one would not
    if ( name == cSquareLogoResource )
        AppTheme::setApplicationIcon( folder / name );
}

} // namespace

PreloadPlugin::PreloadPlugin()
{
    sInstance = this;
}

PreloadPlugin::~PreloadPlugin()
{
    sInstance = nullptr;
}

PreloadPlugin* PreloadPlugin::instance()
{
    return sInstance;
}

void PreloadPlugin::start()
{
    auto& sync = ConfigServiceSync::instance();
    sync.registerFile(
        { .name = WebServices::ConfigService::getThemeFileName(),
          .priority = cThemePriority,
          .apply = []( const std::filesystem::path& path, const std::shared_ptr<MR::UniqueTemporaryFolder>& folder )
          {
              AppConfig::Files::setWebTheme( std::filesystem::path( path ), folder );
              AppTheme::load();
              return true;
          } } );
    sync.registerFile(
        { .name = WebServices::ConfigService::getIconsFileName(),
          .priority = cIconsPriority,
          .apply =
              [this]( const std::filesystem::path& path, const std::shared_ptr<MR::UniqueTemporaryFolder>& folder )
          {
              iconsArchiveApplied_ = true;
              const bool applied = sApplyIcons( path, *folder );
              if ( !applied )
                  Logs::error( "Failed to apply downloaded icons." );
              return applied;
          },
          .settled = [this]() { completeIcons_(); } } );
    sync.registerFile(
        { .name = WebServices::ConfigService::getStylesFileName(),
          .priority = cStylesPriority,
          .apply = []( const std::filesystem::path& path, const std::shared_ptr<MR::UniqueTemporaryFolder>& )
          {
              HelpersUI::StyleManager::instance().initStyles( path );
              return true;
          } } );
    // The marks go with the theme, and are optional as it is not: an account that sends none keeps ours, but the start
    // waits for the answer either way, so none of its colours is seen twice
    sync.registerFile(
        { .name = WebServices::ConfigService::getSquareLogoFileName(),
          .priority = cSquareLogoPriority,
          .required = false,
          .apply = [this]( const std::filesystem::path& path, const std::shared_ptr<MR::UniqueTemporaryFolder>& folder )
          {
              applyLogoAfterIcons_( [folder, path]() { sApplyLogo( path, cSquareLogoResource ); } );
              return true;
          } } );
    sync.registerFile(
        { .name = WebServices::ConfigService::getWideLogoFileName(),
          .priority = cWideLogoPriority,
          .required = false,
          .apply = [this]( const std::filesystem::path& path, const std::shared_ptr<MR::UniqueTemporaryFolder>& folder )
          {
              applyLogoAfterIcons_( [folder, path]() { sApplyLogo( path, cWideLogoResource ); } );
              return true;
          } } );
    sync.setOnRequiredFailed( []( const std::string& error ) { showErrorAndExit_( error ); } );

#ifndef __EMSCRIPTEN__
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
#else
    dataConnection_ = DataModel::signal().connect(
        []( const Event& event )
#endif
        {
            // what the account's look changed is drawn at once: the splash goes, and the frames after it are forced
            if ( event.type() == Event::Type::AppInitialized )
                MR::getViewerInstance().incrementForceRedrawFrames( 4, true );
#ifndef __EMSCRIPTEN__
            else if ( event.type() == Event::Type::AuthorizationNetworkError )
            {
                if ( !Application::isInitialized() && !showNoInternetDialog_ )
                {
                    showNoInternetDialog_ = true;
                    Logs::error( "No internet connection. No access to the authorization service." );
                }
            }
            else if ( event.type() == Event::Type::Authorized )
            {
                showNoInternetDialog_ = false;
            }
#endif
        } );
}

void PreloadPlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );

    // High priority so overlay is drawn above other content
    MR::MultiListener<MR::PreDrawListener>::connect( viewer, 99 );
}

void PreloadPlugin::shutdown()
{
    dataConnection_.disconnect();
    MR::MultiListener<MR::PreDrawListener>::disconnect();
}

void PreloadPlugin::preDraw_()
{
    if ( Application::isInitialized() )
    {
        if ( !shortcutsEnabled_ )
        {
            shortcutsEnabled_ = true;
            sSetShortcutsEnabled( true );
        }
#ifndef EMSCRIPTEN
        ImGuiHelpers::closePopup( OVERLAY_POPUP_WINDOW_NAME );
#endif
        return;
    }

    // Disable shortcuts while preload overlay is active
    sSetShortcutsEnabled( false );
#ifndef EMSCRIPTEN
    drawOverlay_();
#endif

    if ( showConfigErrorDialog_ )
        drawConfigErrorDialog_();
#ifndef __EMSCRIPTEN__
    else if ( showNoInternetDialog_ )
        drawNoInternetDialog_();
#endif
}

void PreloadPlugin::completeIcons_()
{
    // the service sends no archive: nothing of an earlier one stays
    if ( !iconsArchiveApplied_ )
    {
        sClearUserResources();
        sReloadUserResources();
    }

    // the archive is on disk, or will not be: the logos that waited go over it now, before the splash goes
    iconsSettled_ = true;
    for ( const auto& apply : logosAfterIcons_ )
        apply();
    logosAfterIcons_.clear();
}

void PreloadPlugin::applyLogoAfterIcons_( std::function<void()> apply )
{
    if ( iconsSettled_ )
        apply();
    else
        logosAfterIcons_.push_back( std::move( apply ) );
}

void PreloadPlugin::drawOverlay_()
{
    if ( !glfwGetPrimaryMonitor() )
        return;

    bool showOverlay = MLHelpers::getConfig<bool, "technical.Plugins.PreloadPlugin.showOverlay">();
    if ( !showOverlay )
        return;

    const auto bgColor = MLHelpers::getConfig<MR::Color, "technical.Plugins.PreloadPlugin.backgroundColor">();
    ImGui::PushStyleColor( ImGuiCol_WindowBg, bgColor.getUInt32() );
    ImGui::PushStyleColor( ImGuiCol_Border, MR::Color::transparent().getUInt32() );

    const auto& fbSize = MR::getViewerInstance().framebufferSize;
    const ImVec2 size( float( fbSize.x ), float( fbSize.y ) );

    MR::ImGuiMV::SetNextWindowPosMainViewport( ImVec2( 0.0f, 0.0f ), ImGuiCond_Always );
    ImGui::SetNextWindowSize( size, ImGuiCond_Always );

    const auto windowFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNavFocus |
        ImGuiWindowFlags_NoInputs;

    ImGui::Begin( OVERLAY_WINDOW_NAME, nullptr, windowFlags );

    if ( !splashImage_ )
    {
        // Zag Taishev: splash image size, copied from MR::DefaultSplashWindow::positioning_
        // except from that we get work area from current monitor instead of primary monitor
        GLFWmonitor* monitor = nullptr;
        GLFWwindow* window = glfwGetCurrentContext();
        if ( window )
            monitor = glfwGetWindowMonitor( window );
        if ( !monitor )
            monitor = glfwGetPrimaryMonitor();
        if ( !monitor )
            Logs::error( "Couldn't get monitor to get work area for splash image" );

        int workAreaX = 0, workAreaY = 0, workAreaW = 0, workAreaH = 0;
        glfwGetMonitorWorkarea( monitor, &workAreaX, &workAreaY, &workAreaW, &workAreaH );
        Logs::info( "Monitor area to setup splash image size: width={}, height={}", workAreaW, workAreaH );
        Logs::info( "Monitor upper-left corner: x={}, y={}", workAreaX, workAreaY );
        const float width = 0.6f * float( workAreaW );

        // The vector one is rasterized at the size it is drawn at - the width above is six tenths of a
        // monitor, so a raster of a fixed size is stretched on a large one. It goes through the svg of
        // the resources, which is where an account's own picture would land
        const auto& backgroundVector =
            MLHelpers::getConfig<std::filesystem::path, "technical.SplashWindow.BackgroundVector">();
        if ( !backgroundVector.empty() )
        {
            if ( const auto native =
                     ImGuiHelpers::getSVGNativeSize( ImGuiHelpers::getSvgFileByNameFromResource( backgroundVector ) );
                 native && native->x > 0.f )
            {
                splashImageSize_ = { width, width * native->y / native->x };
                splashImage_ = ImGuiHelpers::loadIconSVG( backgroundVector, splashImageSize_ );
            }
            else
            {
                Logs::error( "Splash: {} is not in the resources", PathUtils::pathToString( backgroundVector ) );
            }
        }

        if ( !splashImage_ )
        {
            const auto& backgroundPicture =
                MLHelpers::getConfig<std::filesystem::path, "technical.SplashWindow.BackgroundPicture">();
            splashImage_ = ImGuiHelpers::loadImGuiImage( Utils::Platform::resourceDir() / backgroundPicture );
            if ( splashImage_ )
                splashImageSize_ = {
                    width, width * float( splashImage_->getImageHeight() ) / float( splashImage_->getImageWidth() ) };
        }
    }

    if ( splashImage_ )
    {
        ImGui::SetCursorPos( ImVec2{ ( size.x - splashImageSize_.x ) * 0.5f, ( size.y - splashImageSize_.y ) * 0.5f } );
        ImGui::Image( *splashImage_, splashImageSize_ );
    }

    ImGui::End();

    ImGui::PushStyleColor( ImGuiCol_PopupBg, MR::Color::transparent().getUInt32() );

    MR::ImGuiMV::SetNextWindowPosMainViewport( ImVec2( 0.0f, 0.0f ), ImGuiCond_Always );

    ImGui::SetNextWindowSize( size, ImGuiCond_Always );

    // draw fake popup for bloking contexts
    if ( !ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopup ) )
    {
        ImGui::OpenPopup( OVERLAY_POPUP_WINDOW_NAME );
    }

    if ( ImGui::IsPopupOpen( OVERLAY_POPUP_WINDOW_NAME ) )
    {
        ImGui::BeginPopup( OVERLAY_POPUP_WINDOW_NAME, windowFlags );
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor( 3 );
}

void PreloadPlugin::showErrorAndExit_( const std::string& error )
{
    Logs::error( "{}", error );
    MR::CommandLoop::appendCommand(
        []()
        {
            if ( auto* plugin = PreloadPlugin::instance() )
                plugin->showConfigErrorDialog_ = true;
        },
        MR::CommandLoop::StartPosition::AfterPluginInit );
}

void PreloadPlugin::drawConfigErrorDialog_()
{
    showConfigErrorDialog_ = HelpersUI::ImGuiDrawModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::Error,
          .name = s_tr( "Configuration service error!" ),
          .texts =
              { { s_tr( "Application can't be opened." ) },
                { s_tr( "Check your configuration settings and try again." ) } },
          .okYesCallback = []() { glfwSetWindowShouldClose( MR::Viewer::instance()->window, GLFW_TRUE ); },
          .closeByEsc = false,
          .closeByMouseClickedOutDialog = false } );
}

#ifndef __EMSCRIPTEN__
void PreloadPlugin::drawNoInternetDialog_()
{
    // Retry only hides dialog: asyncAuthorizationTask_ tries again on its own, dialog returns if it fails
    showNoInternetDialog_ = HelpersUI::ImGuiDrawModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::YesNo,
          .name = s_tr( "No internet connection" ),
          .texts =
              { s_tr( "SmileInspector needs an internet connection to work." ),
                s_tr( "Check your connection and try again." ) },
          .noCallback = []() { glfwSetWindowShouldClose( MR::Viewer::instance()->window, GLFW_TRUE ); },
          .yesButtonName = s_tr( "Retry" ),
          .noButtonName = s_tr( "Exit" ),
          .closeByEsc = false,
          .closeByMouseClickedOutDialog = false } );
}
#endif

// Plugin registration
MRVIEWER_PLUGIN_REGISTRATION( PreloadPlugin )
