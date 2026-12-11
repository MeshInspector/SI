#include "PlatformUI.h"

#include "Utils/Logs.h"

#include "imgui.h"

// We undefined this in the PCH, need to redefine it here.
#define interface __STRUCT__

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

#if defined( __EMSCRIPTEN__ )
#include <emscripten/emscripten.h>
#endif

#include <GLFW/glfw3.h>

namespace
{

template <typename T>
T sChooseSpecificValue( [[maybe_unused]] T valueForWin32, [[maybe_unused]] T valueForMac )
{
#if defined( _WIN32 )
    return std::move( valueForWin32 );
#elif defined( __APPLE__ )
    return std::move( valueForMac );
#elif defined( __EMSCRIPTEN__ )
    static const bool isMac = bool( EM_ASM_INT( return is_mac() ) );
    if ( isMac )
        return std::move( valueForMac );
    else
        return std::move( valueForWin32 ); // default
#else
    return std::move( valueForWin32 ); // default
#endif
}

} // namespace

namespace PlatformUI
{

bool isMac()
{
#ifdef _WIN32
    return false;
#elif defined( __APPLE__ )
    return true;
#elif defined( __EMSCRIPTEN__ )
    const bool isMac = bool( EM_ASM_INT( return is_mac() ) );
    return isMac;
#else
    return false;
#endif
}

bool hasMouse()
{
#ifdef _WIN32
    // EK: poor solution for laptops and VMs, but false positives are fine for now
    return GetSystemMetrics( SM_MOUSEPRESENT ) != 0;
#elif defined( __EMSCRIPTEN__ )
    const bool hasMouse = bool( EM_ASM_INT( return hasMouse() ) );
    return hasMouse;
#else
    return true;
#endif
}

std::string getAltButtonName()
{
    return sChooseSpecificValue<std::string>( "Alt", "Option" );
}

void SetBusyCursor( bool isBusy )
{
    (void)isBusy;
#ifdef _WIN32
#ifndef EMSCRIPTEN
    static HCURSOR busyCursor = LoadCursor( NULL, IDC_WAIT ); // Windows "busy" cursor
    static HCURSOR defaultCursor = LoadCursor( NULL, IDC_ARROW );
    SetCursor( isBusy ? busyCursor : defaultCursor );
#endif // !EMSCRIPTEN
#endif // _WIN32
}

/// Clipboard support for emscripten
#ifdef EMSCRIPTEN

// IMGUI IO interface
static void SetClipboardTextFnWasmImpl( ImGuiContext* ctx, const char* text )
{
    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();

    if ( platform_io.Platform_ClipboardUserData )
    {
        ClipboardProvider* provider = reinterpret_cast<ClipboardProvider*>( platform_io.Platform_ClipboardUserData );
        provider->setClipboardText( text ? text : std::string() );
    }
}

static const char* GetClipboardTextWasmImpl( ImGuiContext* ctx )
{
    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();

    if ( platform_io.Platform_ClipboardUserData )
    {
        ClipboardProvider* provider = reinterpret_cast<ClipboardProvider*>( platform_io.Platform_ClipboardUserData );

        // trick to hold returned storage memory. PS. Do not assign at the line with definition.
        static std::string staticBuffer;
        staticBuffer = provider->getClipboardText();
        return staticBuffer.c_str();
    }
    static std::string empty;
    return empty.c_str();
}

// browser callback
extern "C"
{
EMSCRIPTEN_KEEPALIVE int pasteSICallback( const char* text, void* user_data_ctx )
{
    if ( user_data_ctx )
    {
        Logs::info( "clipboard capture: got {} from browser", std::string( text ) );

        ClipboardProvider* provider = reinterpret_cast<ClipboardProvider*>( user_data_ctx );
        provider->setBuffer( text ? text : std::string() );
    }
    return 0;
}
}

// ClipboardProvider implementation
ClipboardProvider::ClipboardProvider()
{
    Logs::info( "clipboard capture enabled" );
    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();

    imgui_get_clipboard_fn_backup_ = platform_io.Platform_GetClipboardTextFn;
    imgui_set_clipboard_fn_backup_ = platform_io.Platform_SetClipboardTextFn;
    imgui_clipboard_data_backup_ = platform_io.Platform_ClipboardUserData;
    platform_io.Platform_GetClipboardTextFn = GetClipboardTextWasmImpl;
    platform_io.Platform_SetClipboardTextFn = SetClipboardTextFnWasmImpl;
    platform_io.Platform_ClipboardUserData = (void*)this;

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"
    EM_ASM( setSmileInspectorPasteCallBack( $0 ), this );
#pragma clang diagnostic pop
}

ClipboardProvider::~ClipboardProvider()
{
    Logs::info( "clipboard capture disabled" );

    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
    platform_io.Platform_GetClipboardTextFn = imgui_get_clipboard_fn_backup_;
    platform_io.Platform_SetClipboardTextFn = imgui_set_clipboard_fn_backup_;
    platform_io.Platform_ClipboardUserData = imgui_clipboard_data_backup_;

    EM_ASM( removeSmileInspectorPasteCallBack() );
}

void ClipboardProvider::setClipboardText( const std::string& text )
{
    setBuffer( text );
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"
    EM_ASM( navigator.clipboard.writeText( UTF8ToString( $0 ) ), text.c_str() );
#pragma clang diagnostic pop
}
#else

ClipboardProvider::ClipboardProvider()
{}
ClipboardProvider::~ClipboardProvider()
{}
void ClipboardProvider::setClipboardText( const std::string& )
{}

#endif

namespace
{

bool sHasMiddleMouseButton()
{
    if ( !hasMouse() )
        return false;

#ifdef _WIN32
    // EK: poor solution for laptops and VMs, but false positives are fine  for now
    int buttonCount = GetSystemMetrics( SM_CMOUSEBUTTONS );
    return buttonCount >= 3;
#elif defined( __APPLE__ )
    return false;
#elif defined( __EMSCRIPTEN__ )
    return isMac() ? false : true;
#else
    return false;
#endif
}

} // namespace

std::map<MR::MouseMode, MR::MouseController::MouseControlKey> getMouseModeToControlsMap(
    MR::MouseButton rotation, MR::MouseButton translation )
{
    if ( rotation == MR::MouseButton::Middle || translation == MR::MouseButton::Middle )
    {
        if ( !sHasMiddleMouseButton() )
        {
            if ( rotation == MR::MouseButton::Middle )
            {
                rotation = translation == MR::MouseButton::Right ? MR::MouseButton::Left : MR::MouseButton::Right;
            }
            if ( translation == MR::MouseButton::Middle )
            {
                translation = rotation == MR::MouseButton::Right ? MR::MouseButton::Left : MR::MouseButton::Right;
            }
        }
    }

    const MR::MouseController::MouseControlKey translationControlKey{ translation, 0 };
    const MR::MouseController::MouseControlKey rotationControlKey{ rotation, 0 };
    const MR::MouseController::MouseControlKey rollControlKey = { rotationControlKey.btn, GLFW_MOD_CONTROL };

    std::map<MR::MouseMode, MR::MouseController::MouseControlKey> modeToControlsDefaultMap = {
        { MR::MouseMode::Translation, translationControlKey },
        { MR::MouseMode::Rotation, rotationControlKey },
        { MR::MouseMode::Roll, rollControlKey } };
    return modeToControlsDefaultMap;
}

} // namespace PlatformUI
