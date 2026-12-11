#pragma once
#include "exports.h"

#include "MRViewer/MRMouse.h"
#include "MRViewer/MRMouseController.h"

#include <map>
#include <string>

struct ImGuiContext;

// What the interface has to ask the operating system: the cursor, the clipboard, the mouse it is
// driven with, what the platform calls a modifier. It lives here rather than in Utils, which is the
// bottom of the hierarchy and has no business knowing about ImGui or GLFW. The windows a second
// monitor needs are a subject of their own, and only the desktop application has them: MultiViewport.
namespace PlatformUI
{

// Mouse detection functions (Windows only, returns false on other platforms)
// Returns true if a mouse is present
BASICUTILS_API bool hasMouse();

BASICUTILS_API bool isMac();

// Alt - for Windows, Option - for MacOS
BASICUTILS_API std::string getAltButtonName();

BASICUTILS_API void SetBusyCursor( bool isBusy );

// provides clipboard support for non-major platforms, e.g. Wasm
class ClipboardProvider
{
public:
    BASICUTILS_API ClipboardProvider();
    BASICUTILS_API virtual ~ClipboardProvider();

    BASICUTILS_API std::string getClipboardText() const { return buffer_; };
    BASICUTILS_API void setClipboardText( const std::string& text );

    void setBuffer( const std::string& text ) { buffer_ = text; };
private:
    std::string buffer_;

#ifdef EMSCRIPTEN // the handlers of ImGui are replaced, and put back, only there
    const char* ( *imgui_get_clipboard_fn_backup_ )( ImGuiContext* ctx ) = nullptr;
    void ( *imgui_set_clipboard_fn_backup_ )( ImGuiContext* ctx, const char* text ) = nullptr;
    void* imgui_clipboard_data_backup_ = nullptr;
#endif
};

BASICUTILS_API std::map<MR::MouseMode, MR::MouseController::MouseControlKey> getMouseModeToControlsMap(
    MR::MouseButton rotation, MR::MouseButton translation );

} // namespace PlatformUI

#define SET_BUSY_BLOCK \
    PlatformUI::SetBusyCursor( true ); \
    MLHELPERS_FINALLY(PlatformUI::SetBusyCursor( false ););
