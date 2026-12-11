#include "MultiViewport.h"

#include "Utils/Logs.h"

#include "MRViewer/MRUIStyle.h"
#include "MRViewer/MRViewer.h"

#include "imgui.h"

// We undefined this in the PCH, need to redefine it here.
#define interface __STRUCT__

#ifdef _WIN32
#pragma warning( push )
#pragma warning( disable : 4005 )

#include <Windows.h>

#define GLFW_EXPOSE_NATIVE_WIN32

#include "MRViewer/MRGladGlfw.h"
#include <GLFW/glfw3native.h>

#undef max
#undef min
#undef small
#undef interface

#pragma warning( pop )
#endif

#include <GLFW/glfw3.h>

// ------------------------------------------------------
// Missing typedefs: ImGui does NOT define these publically.
// ------------------------------------------------------
typedef void ( *ImGuiPlatform_CreateWindow )( ImGuiViewport* vp );
typedef void ( *ImGuiPlatform_DestroyWindow )( ImGuiViewport* vp );
typedef void ( *ImGuiPlatform_ShowWindow )( ImGuiViewport* vp );
typedef void ( *ImGuiPlatform_SetWindowPos )( ImGuiViewport* vp, ImVec2 pos );
typedef void ( *ImGuiPlatform_SetWindowSize )( ImGuiViewport* vp, ImVec2 size );

// ------------------------------------------------------
// Global storage for original platform callbacks
// ------------------------------------------------------
#ifdef _WIN32

static ImGuiPlatform_CreateWindow g_OrigCreateWindow = nullptr;
static ImGuiPlatform_DestroyWindow g_OrigDestroyWindow = nullptr;
static ImGuiPlatform_ShowWindow g_OrigShowWindow = nullptr;
static ImGuiPlatform_SetWindowPos g_OrigSetWindowPos = nullptr;
static ImGuiPlatform_SetWindowSize g_OrigSetWindowSize = nullptr;

static HWND g_MainWindow = nullptr;
static WNDPROC g_OrigWndProc = nullptr;
constexpr UINT WM_RESTORE_VIEWPORTS = WM_APP + 100;

namespace
{

static void glfw_key_callback( GLFWwindow* /*window*/, int key, int /*scancode*/, int action, int modifier )
{
    auto viewer = &MR::getViewerInstance();
    viewer->emplaceEvent(
        "Key press",
        [action, key, modifier, viewer]()
        {
            if ( action == GLFW_PRESS )
                viewer->keyDown( key, modifier );
            else if ( action == GLFW_RELEASE )
                viewer->keyUp( key, modifier );
            else if ( action == GLFW_REPEAT )
                viewer->keyRepeat( key, modifier );
        } );
}

// Hangs the callback above on every window but the main one, once a frame. Nothing is remembered on
// purpose: glfwSetKeyCallback is a pointer write, so repeating it costs nothing, while a window ImGui
// replaced - which it does when a viewport loses focus - is hooked again in the same frame it appears.
// Asking the viewports rather than the windows also spares every dialog from knowing about any of this
class KeysOfSecondaryWindows : public MR::MultiListener<MR::PreDrawListener>
{
private:
    virtual void preDraw_() override
    {
        const ImGuiViewport* const mainViewport = ImGui::GetMainViewport();
        for ( ImGuiViewport* viewport : ImGui::GetPlatformIO().Viewports )
        {
            if ( viewport == mainViewport || !viewport->PlatformHandle )
                continue;

            glfwSetKeyCallback( (GLFWwindow*)viewport->PlatformHandle, glfw_key_callback );
        }
    }
};

KeysOfSecondaryWindows sKeysOfSecondaryWindows;

// MeshLib rescales the UI by 0/0 when a viewport rectangle changes in a minimized window; keep the last finite scale
class FiniteUiScale : public MR::MultiListener<MR::PreDrawListener>
{
private:
    virtual void preDraw_() override
    {
        const float scale = MR::UI::scale();
        if ( std::isfinite( scale ) && scale > 0.f )
            lastFiniteScale_ = scale;
        else if ( lastFiniteScale_ > 0.f )
            MR::UI::detail::setScale( lastFiniteScale_ );
    }

    float lastFiniteScale_ = 0.f;
};

FiniteUiScale sFiniteUiScale;

// We no longer use child windows, only owned top-level tool windows.
// Custom CreateWindow: make secondary viewports owned by the main window
static void customCreateWindow( ImGuiViewport* vp )
{
    if ( !g_OrigCreateWindow )
        return;

    // Let ImGui + GLFW create the native window first
    g_OrigCreateWindow( vp );

    HWND hWnd = (HWND)vp->PlatformHandleRaw;
    if ( !hWnd )
        return;

    ImGuiViewport* mainVp = ImGui::GetMainViewport();
    if ( vp->ID == mainVp->ID )
        return; // main viewport untouched

    // Ensure main window handle is valid
    if ( !g_MainWindow )
        g_MainWindow = glfwGetWin32Window( MR::getViewerInstance().window );

    if ( !g_MainWindow )
    {
        Logs::warn( "[ViewportHook] Main window handle is null, cannot configure viewport %u", (unsigned)vp->ID );
        return;
    }

    // Make this viewport an OWNED WINDOW (not a child)
    SetWindowLongPtrW( hWnd, GWLP_HWNDPARENT, (LONG_PTR)g_MainWindow );

    // Adjust extended styles:
    // Remove WS_EX_APPWINDOW to hide from taskbar
    // Add WS_EX_TOOLWINDOW to hide from Alt+Tab
    LONG ex = GetWindowLongW( hWnd, GWL_EXSTYLE );
    ex &= ~( WS_EX_APPWINDOW );
    ex |= WS_EX_TOOLWINDOW;
    SetWindowLongW( hWnd, GWL_EXSTYLE, ex );

    // Apply the style changes
    SetWindowPos( hWnd, NULL, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED );

    Logs::info(
        "[ViewportHook] Created owned viewport %u hwnd=%p owner=%p", (unsigned)vp->ID, (void*)hWnd,
        (void*)g_MainWindow );
}

// ShowWindow hook: keep main window default, secondary - show without activation
static void customShowWindow( ImGuiViewport* vp )
{
    HWND hWnd = (HWND)vp->PlatformHandleRaw;

    ImGuiViewport* mainVp = ImGui::GetMainViewport();

    // Main viewport: let original backend handle it
    if ( vp->ID == mainVp->ID )
    {
        if ( g_OrigShowWindow )
            g_OrigShowWindow( vp );
        return;
    }

    if ( hWnd )
    {
        // Show secondary viewport without stealing focus
        ShowWindow( (HWND)hWnd, SW_SHOWNOACTIVATE );
        return;
    }

    if ( g_OrigShowWindow )
        g_OrigShowWindow( vp );
}

// Do not change positions anymore, keep backend behavior
static void customSetWindowPos( ImGuiViewport* vp, ImVec2 pos )
{
    if ( g_OrigSetWindowPos )
        g_OrigSetWindowPos( vp, pos );
}

// Allow resizing normally
static void customSetWindowSize( ImGuiViewport* vp, ImVec2 size )
{
    if ( g_OrigSetWindowSize )
        g_OrigSetWindowSize( vp, size );
}

LRESULT CALLBACK mainWindowCustomProcessig( HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam )
{
    switch ( msg )
    {
    case WM_ACTIVATE:
        {
            // LOWORD(wParam):
            // WA_INACTIVE   = 0
            // WA_ACTIVE     = 1
            // WA_CLICKACTIVE = 2

            UINT state = LOWORD( wParam );

            if ( state == WA_ACTIVE || state == WA_CLICKACTIVE )
            {
                // Call restore later to avoid interfering with ImGui
                PostMessageA( hWnd, WM_RESTORE_VIEWPORTS, 0, 0 );
            }
        }
        break;

    case WM_RESTORE_VIEWPORTS:
        {
            MultiViewport::restoreAll();
        }
        break;

    default:
        break;
    }

    return CallWindowProcA( g_OrigWndProc, hWnd, msg, wParam, lParam );
}

static void mainWindowHooksInstaller()
{
    if ( !g_MainWindow )
        g_MainWindow = glfwGetWin32Window( MR::getViewerInstance().window );

    if ( !g_MainWindow )
    {
        Logs::warn( "[ViewportHook] Cannot find main window handle" );
        return;
    }

    if ( !g_OrigWndProc )
    {
        g_OrigWndProc = (WNDPROC)SetWindowLongPtrA( g_MainWindow, GWLP_WNDPROC, (LONG_PTR)mainWindowCustomProcessig );

        Logs::info( "[ViewportHook] Main window subclass installed" );
    }
}

} // namespace

#endif

namespace MultiViewport
{

void installMainWindowHook()
{
#ifdef _WIN32
    mainWindowHooksInstaller();
#endif
}

void minimizeAll()
{
#ifdef _WIN32
    ImGuiPlatformIO& io = ImGui::GetPlatformIO();
    ImGuiViewport* mainVp = ImGui::GetMainViewport();

    Logs::info( "[ViewportHook] Minimizing secondary viewports" );

    for ( int i = 0; i < io.Viewports.Size; ++i )
    {
        ImGuiViewport* vp = io.Viewports[i];
        if ( !vp || vp->ID == mainVp->ID )
            continue;

        HWND hWnd = (HWND)vp->PlatformHandleRaw;
        if ( !hWnd )
            continue;

        // Correct minimize for popup/tool windows
        ShowWindow( hWnd, SW_MINIMIZE );
    }
#endif
}

void restoreAll()
{
#ifdef _WIN32
    ImGuiPlatformIO& io = ImGui::GetPlatformIO();
    ImGuiViewport* mainVp = ImGui::GetMainViewport();

    Logs::info( "[ViewportHook] Restoring secondary viewports" );

    for ( int i = 0; i < io.Viewports.Size; ++i )
    {
        ImGuiViewport* vp = io.Viewports[i];
        if ( !vp || vp->ID == mainVp->ID )
            continue;

        HWND hWnd = (HWND)vp->PlatformHandleRaw;
        if ( !hWnd )
            continue;

        // Show the window (if hidden)
        ShowWindow( hWnd, SW_SHOWNOACTIVATE );

        // Bring above main window, but do not activate
        SetWindowPos( hWnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE );

        // Return back to normal z-order without losing position
        SetWindowPos( hWnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE );
    }
#endif
}

// ------------------------------------------------------
// Install hooks once after GLFW/ImGui initialization
// Call this at startup.
// ------------------------------------------------------
void installHooks()
{
#ifdef _WIN32
    ImGuiPlatformIO& io = ImGui::GetPlatformIO();

    // capture the main window HWND
    g_MainWindow = glfwGetWin32Window( MR::getViewerInstance().window );

    // Backup originals
    g_OrigCreateWindow = io.Platform_CreateWindow;
    g_OrigDestroyWindow = io.Platform_DestroyWindow;
    g_OrigShowWindow = io.Platform_ShowWindow;
    g_OrigSetWindowPos = io.Platform_SetWindowPos;
    g_OrigSetWindowSize = io.Platform_SetWindowSize;

    // Replace with custom handlers
    io.Platform_CreateWindow = customCreateWindow;
    io.Platform_ShowWindow = customShowWindow;
    io.Platform_SetWindowPos = customSetWindowPos;
    io.Platform_SetWindowSize = customSetWindowSize;

    sKeysOfSecondaryWindows.connect( &MR::getViewerInstance() );
    // ahead of every other pre-draw listener: some of them already lay out windows, the activity button among them
    sFiniteUiScale.connect(
        &MR::getViewerInstance(), std::numeric_limits<int>::min(), boost::signals2::connect_position::at_front );

    Logs::info( "[ViewportHook] ImGui viewport hooks installed" );
#endif
}

void focus( ImGuiViewport* viewport )
{
#ifdef _WIN32
    ImGuiPlatformIO& io = ImGui::GetPlatformIO();
    if ( io.Platform_SetWindowFocus )
        io.Platform_SetWindowFocus( viewport );
#else
    (void)viewport;
#endif
}

} // namespace MultiViewport
