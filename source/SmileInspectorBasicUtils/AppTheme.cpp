#include "AppTheme.h"

#include "ColorPalette.h"

#include "Settings/AppConfig.h"

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRSystemPath.h"
#include "MRViewer/MRColorTheme.h"

#include <json/value.h>

#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <utility>

#ifdef __EMSCRIPTEN__
#include <emscripten/em_asm.h> // MAIN_THREAD_EM_ASM
#endif

// The same dance as in Utils/PlatformDepended.cpp: the PCH undefines `interface`, and Windows.h
// brings macros that collide with names of ours.
#ifdef _WIN32
#define interface __STRUCT__
#pragma warning( push )
#pragma warning( disable : 4005 )

#include <Windows.h>

#define GLFW_EXPOSE_NATIVE_WIN32

#include "MRViewer/MRGladGlfw.h"
#include "MRViewer/MRViewer.h"
#include <GLFW/glfw3native.h>

#undef max
#undef min
#undef small
#undef interface

#pragma warning( pop )
#endif

namespace
{

std::optional<Json::Value> sRead( const std::filesystem::path& path )
{
    auto json = MR::deserializeJsonValue( path );
    if ( !json )
    {
        Logs::error( "Theme: cannot read {}: {}", PathUtils::pathToString( path ), json.error() );
        return {};
    }
    return json.value();
}

// A colour rather than a section of the theme: it is taken whole, since half of ours under half of
// theirs is no colour at all - a "ref" of ours left beside the components they wrote.
bool sIsColor( const Json::Value& value )
{
    return value.isObject() && ( value.isMember( "r" ) || value.isMember( "ref" ) );
}

// The theme of an account laid over ours, section by section, so that it names what it brands and
// inherits the rest: a Palette of four entries is a whole theme, and the rest of the file need not exist.
void sOverlay( Json::Value& ours, const Json::Value& theirs )
{
    for ( const std::string& member : theirs.getMemberNames() )
    {
        const Json::Value& value = theirs[member];
        const bool bothSections =
            value.isObject() && ours.isMember( member ) && ours[member].isObject() && !sIsColor( value );
        if ( bothSections )
            sOverlay( ours[member], value );
        else
            ours[member] = value;
    }
}

// Our theme, an account's over it, and every name replaced by the colour it stands for: MR::ColorTheme
// knows nothing of a palette and has to be handed plain colours.
std::optional<Json::Value> sResolvedTheme( const std::filesystem::path& path, const std::filesystem::path& over = {} )
{
    auto theme = sRead( path );
    if ( !theme )
        return {};

    // What the account branded itself with: the palette works out the rest from the accent for every
    // name it left alone, ours included, so a brand does not keep our green under its own colour.
    std::set<std::string> branded;
    if ( !over.empty() )
    {
        if ( const auto account = sRead( over ) )
        {
            for ( const std::string& name : std::as_const( account.value() )["Palette"].getMemberNames() )
                branded.insert( name );
            sOverlay( theme.value(), account.value() );
        }
        else
        {
            Logs::error( "Theme: {} is left unbranded", PathUtils::pathToString( path ) );
        }
    }

    ColorPalette::resolveReferences( theme.value(), branded );
    return theme.value();
}

#ifndef __EMSCRIPTEN__
// Writes the resolved theme where MR::ColorTheme looks for a user theme, taking the place of a plain
// copy. Off-web only: on wasm the theme goes straight into MR::ColorTheme, there is nowhere to write it.
bool sWriteTheme( const std::optional<Json::Value>& theme, const std::filesystem::path& to )
{
    if ( !theme )
        return false;

    std::error_code ec;
    std::filesystem::create_directories( to.parent_path(), ec );
    if ( ec )
    {
        Logs::error( "Theme: cannot create {}", PathUtils::pathToString( to.parent_path() ) );
        return false;
    }

    if ( const auto written = MR::serializeJsonValue( theme.value(), to ); !written )
    {
        Logs::error( "Theme: cannot write {}: {}", PathUtils::pathToString( to ), written.error() );
        return false;
    }
    return true;
}
#endif // !__EMSCRIPTEN__

} // namespace

namespace AppTheme
{

void load()
{
    // Ours is always the ground: an account brands itself by naming a few colours over it, and what it
    // says nothing about - the ribbon, the scene, every colour a portal does not collect - stays ours.
    const std::filesystem::path themeFile = AppConfig::Files::theme();
    const std::filesystem::path appTheme = MR::SystemPath::getResourcesDirectory() / themeFile;
    const std::filesystem::path webTheme = AppConfig::Files::webTheme();
    Logs::info(
        "Loading color theme{}...",
        webTheme.empty() ? std::string() : " branded by " + PathUtils::pathToString( webTheme ) );

    const auto theme = sResolvedTheme( appTheme, webTheme );

#ifndef __EMSCRIPTEN__
    const std::filesystem::path userTheme = MR::ColorTheme::getUserThemesDirectory() / themeFile;
    if ( sWriteTheme( theme, userTheme ) )
    {
        MR::ColorTheme::setupByTypeName( MR::ColorTheme::Type::User, PathUtils::pathToString( themeFile.stem() ) );
        // file is shared by running instances: another one may be writing it while it is read above
        MR::ColorTheme::setupFromJson( theme.value() );
    }
    else
    {
        MR::ColorTheme::setupFromFile( appTheme );
    }
#else
    if ( theme )
        MR::ColorTheme::setupFromJson( theme.value() );
#endif
}

void setApplicationIcon( const std::filesystem::path& svgFile )
{
#ifdef __EMSCRIPTEN__
    std::ifstream in( svgFile, std::ios::binary );
    const std::string svg{ std::istreambuf_iterator<char>( in ), std::istreambuf_iterator<char>() };
    if ( svg.empty() )
    {
        Logs::error( "Favicon: {} is empty", PathUtils::pathToString( svgFile ) );
        return;
    }

    // Synchronous on purpose: an async one would run after this string has gone. On the quoting and
    // the pragma, see the EM_ASM in UIUtils.cpp - single quotes there are a preprocessor error.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"
    // clang-format off
    MAIN_THREAD_EM_ASM({
        var svg = UTF8ToString($0);
        var link = document.getElementById("app-favicon");
        if (!link) {
            link = document.createElement("link");
            link.id = "app-favicon";
            link.rel = "icon";
            document.head.appendChild(link);
        }
        link.type = "image/svg+xml";
        link.href = "data:image/svg+xml," + encodeURIComponent(svg);
    }, svg.c_str() );
    // clang-format on
#pragma clang diagnostic pop
#else
    // the desktop keeps the icon of the executable for now: the window, the taskbar and the Dock alike
    (void)svgFile;
#endif
}

void setWindowIcon( IconID iconId )
{
#ifdef _WIN32
    const auto window = MR::getViewerInstance().window;
    if ( !window )
        return;
    const HWND hwnd = glfwGetWin32Window( window );

    // each of the two in the size the window's dpi asks for; the icon holds 16 to 256 pixels, shared by the module
    const UINT dpi = GetDpiForWindow( hwnd );
    const auto load = [&]( const int metric )
    {
        const int size = GetSystemMetricsForDpi( metric, dpi );
        return LPARAM( LoadImage(
            GetModuleHandle( NULL ), MAKEINTRESOURCE( iconId ), IMAGE_ICON, size, size, LR_DEFAULTCOLOR | LR_SHARED ) );
    };
    SendMessage( hwnd, WM_SETICON, ICON_SMALL, load( SM_CXSMICON ) ); // the title bar
    SendMessage( hwnd, WM_SETICON, ICON_BIG, load( SM_CXICON ) ); // the taskbar and Alt+Tab
#else
    (void)iconId;
#endif
}

std::filesystem::path iconFile()
{
    std::error_code ec;
    if ( const auto account = Utils::Platform::userResourceDir() / u8"svg" / cLogoIcon;
         std::filesystem::exists( account, ec ) )
        return account;
    return Utils::Platform::resourceDir() / u8"resource" / u8"svg" / cLogoIcon;
}

} // namespace AppTheme
