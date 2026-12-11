#pragma once
#include "exports.h"

struct ImGuiViewport;

// Our hooks into the multi-viewport backend of ImGui, for the tool windows the application opens
// outside its main one: owned by it, minimized and restored along with it, and with their keys routed
// back to the viewer. Windows only - everything here does nothing on the other platforms.
namespace MultiViewport
{

// Replaces the platform callbacks of ImGui with ours, and starts routing the keys of every window
// outside the main one back to the viewer. Once, after GLFW and ImGui are up.
COREPLUGINS_API void installHooks();

// Subclasses the main window, which is what notices it being minimized or restored.
COREPLUGINS_API void installMainWindowHook();

COREPLUGINS_API void minimizeAll();
COREPLUGINS_API void restoreAll();
COREPLUGINS_API void focus( ImGuiViewport* viewport );

} // namespace MultiViewport
