#include "LastActivityTime.h"

#include "DataModelUtils/MainThread.h"

// Tests of inactivity: every frame of an open case is logged with what woke the window - input, own event or message
// of the system, and on Windows who sent it. Never in a build that ships
// #define TEST_INACTIVITY

#ifdef TEST_INACTIVITY
#include "MRViewer/MRViewerSignals.h"

#ifdef _WIN32
// before glfw3.h, which defines APIENTRY itself otherwise
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <delayimp.h>
#include <rpc.h>
#pragma comment( lib, "rpcrt4.lib" )
#endif
#include <GLFW/glfw3.h>
#include <magic_enum/magic_enum.hpp>
#endif

namespace
{

LastActivityTime* sInstance{ nullptr };

int sGetMinCaseInactivityTimeForReportInSeconds()
{
    return MLHelpers::getConfig<int, "technical.Metric.minCaseInactivityTimeForReport">();
}

#ifdef TEST_INACTIVITY

// Input of window, the last one
enum class Input
{
    None,
    MouseMove,
    MouseDown,
    MouseUp,
    MouseScroll,
    Drag,
    KeyDown,
    KeyUp,
    KeyRepeat,
    Char,
    Touch,
    TouchpadGesture,
    CursorEnter,
    CursorLeave,
    Focus,
    Resize,
    Rescale
};

// What came before frame: input on main thread, own event from any
struct FrameTrace
{
    Input input = Input::None;
    int code = 0; // button, key or char of input
    std::chrono::steady_clock::time_point inputAt;
    std::atomic<std::chrono::steady_clock::rep> ownEventAt = 0;
    std::chrono::steady_clock::time_point frameAt;
    // state of window at previous frame: its change is message of system, not input
    bool focused = false;
    bool iconified = false;
};

FrameTrace sTrace;
std::vector<boost::signals2::scoped_connection> sInputConnections;

void sNoteInput( const Input input, const int code = 0 )
{
    sTrace.input = input;
    sTrace.code = code;
    sTrace.inputAt = std::chrono::steady_clock::now();
}

// -1 when it never was
long long sMsAgo( const std::chrono::steady_clock::time_point at, const std::chrono::steady_clock::time_point now )
{
    if ( at.time_since_epoch().count() == 0 )
        return -1;
    return std::chrono::duration_cast<std::chrono::milliseconds>( now - at ).count();
}

// What came before this frame: input, own event, previous frame, state of window
std::string sFrameState( GLFWwindow* const window )
{
    const auto now = std::chrono::steady_clock::now();
    const auto previousFrameMs = sMsAgo( sTrace.frameAt, now );
    sTrace.frameAt = now;
    const bool focused = window && glfwGetWindowAttrib( window, GLFW_FOCUSED );
    const bool iconified = window && glfwGetWindowAttrib( window, GLFW_ICONIFIED );
    const auto ownEventAt =
        std::chrono::steady_clock::time_point( std::chrono::steady_clock::duration( sTrace.ownEventAt.load() ) );
    auto state = fmt::format(
        "last input {} {} {} ms ago, own event {} ms ago, previous frame {} ms ago, focused {}{}, iconified {}{}",
        magic_enum::enum_name( sTrace.input ), sTrace.code, sMsAgo( sTrace.inputAt, now ), sMsAgo( ownEventAt, now ),
        previousFrameMs, focused, focused != sTrace.focused ? " (changed)" : "", iconified,
        iconified != sTrace.iconified ? " (changed)" : "" );
    sTrace.focused = focused;
    sTrace.iconified = iconified;
    return state;
}

// Frame of open case: at trace level, at debug after long idle - beside metric of idle
void sLogFrame( const bool longIdle, const std::string& line )
{
    if ( !Logs::isLevelEnabled( longIdle ? spdlog::level::debug : spdlog::level::trace ) )
        return;
    if ( longIdle )
        Logs::debug( "{}", line );
    else
        Logs::trace( "{}", line );
}

// Notes input of window; connected first, and taking nothing
void sConnectInput( MR::Viewer& viewer )
{
    using boost::signals2::at_front;
    auto& signals = viewer.signals();
    auto add = []( const boost::signals2::connection& connection )
    {
        sInputConnections.emplace_back( connection );
    };
    auto noted = []( const Input input )
    {
        return [input]( auto&&... )
        {
            sNoteInput( input );
            return false;
        };
    };
    add( signals.mouseMoveSignal.connect( noted( Input::MouseMove ), at_front ) );
    add( signals.mouseDownSignal.connect(
        []( const MR::MouseButton button, int )
        {
            sNoteInput( Input::MouseDown, int( button ) );
            return false;
        },
        at_front ) );
    add( signals.mouseUpSignal.connect(
        []( const MR::MouseButton button, int )
        {
            sNoteInput( Input::MouseUp, int( button ) );
            return false;
        },
        at_front ) );
    add( signals.mouseScrollSignal.connect( noted( Input::MouseScroll ), at_front ) );
    // dragging emits these instead of mouse move and mouse up
    add( signals.dragStartSignal.connect( noted( Input::Drag ), at_front ) );
    add( signals.dragSignal.connect( noted( Input::Drag ), at_front ) );
    add( signals.dragEndSignal.connect( noted( Input::Drag ), at_front ) );
    add( signals.keyDownSignal.connect(
        []( const int key, int )
        {
            sNoteInput( Input::KeyDown, key );
            return false;
        },
        at_front ) );
    add( signals.keyUpSignal.connect(
        []( const int key, int )
        {
            sNoteInput( Input::KeyUp, key );
            return false;
        },
        at_front ) );
    add( signals.keyRepeatSignal.connect(
        []( const int key, int )
        {
            sNoteInput( Input::KeyRepeat, key );
            return false;
        },
        at_front ) );
    add( signals.charPressedSignal.connect(
        []( const unsigned c, int )
        {
            sNoteInput( Input::Char, int( c ) );
            return false;
        },
        at_front ) );
    add( signals.touchStartSignal.connect( noted( Input::Touch ), at_front ) );
    add( signals.touchMoveSignal.connect( noted( Input::Touch ), at_front ) );
    add( signals.touchEndSignal.connect( noted( Input::Touch ), at_front ) );
    add( signals.touchpadRotateGestureBeginSignal.connect( noted( Input::TouchpadGesture ), at_front ) );
    add( signals.touchpadRotateGestureUpdateSignal.connect( noted( Input::TouchpadGesture ), at_front ) );
    add( signals.touchpadRotateGestureEndSignal.connect( noted( Input::TouchpadGesture ), at_front ) );
    add( signals.touchpadSwipeGestureBeginSignal.connect( noted( Input::TouchpadGesture ), at_front ) );
    add( signals.touchpadSwipeGestureUpdateSignal.connect( noted( Input::TouchpadGesture ), at_front ) );
    add( signals.touchpadSwipeGestureEndSignal.connect( noted( Input::TouchpadGesture ), at_front ) );
    add( signals.touchpadZoomGestureBeginSignal.connect( noted( Input::TouchpadGesture ), at_front ) );
    add( signals.touchpadZoomGestureUpdateSignal.connect( noted( Input::TouchpadGesture ), at_front ) );
    add( signals.touchpadZoomGestureEndSignal.connect( noted( Input::TouchpadGesture ), at_front ) );
    add( signals.cursorEntranceSignal.connect(
        []( const bool entered ) { sNoteInput( entered ? Input::CursorEnter : Input::CursorLeave ); }, at_front ) );
    add( signals.postFocusSignal.connect(
        []( const bool focused ) { sNoteInput( Input::Focus, focused ); }, at_front ) );
    add( signals.postResizeSignal.connect( []( int, int ) { sNoteInput( Input::Resize ); }, at_front ) );
    add( signals.postRescaleSignal.connect( []( float, float ) { sNoteInput( Input::Rescale ); }, at_front ) );
}

#ifdef _WIN32

// Messages of Windows that wake main thread after long sleep, and who posts to window of COM. Main thread found
// woken by IRundown::RundownOid of RPCSS this way - see bugs_to_fix, item 12
using PostMessageWFn = BOOL( WINAPI* )( HWND, UINT, WPARAM, LPARAM );

HHOOK sGetMessageHook = nullptr;
HHOOK sCallWndProcHook = nullptr;
PostMessageWFn sRealPostMessageW = nullptr;
// slots of import tables replaced, with what they held
std::vector<std::pair<ULONG_PTR*, ULONG_PTR>> sPatchedSlots;

// Name of interface @p iid from registry, with its GUID
std::string sInterfaceName( const IID& iid )
{
    wchar_t guid[64] = {};
    StringFromGUID2( iid, guid, 64 );
    const std::wstring key = std::wstring( L"Interface\\" ) + guid;
    wchar_t name[256] = {};
    DWORD size = sizeof( name );
    std::wstring text = guid;
    if ( RegGetValueW( HKEY_CLASSES_ROOT, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, name, &size ) == ERROR_SUCCESS )
        text = std::wstring( name ) + L" " + guid;
    char utf8[512] = {};
    WideCharToMultiByte( CP_UTF8, 0, text.c_str(), -1, utf8, sizeof( utf8 ), nullptr, nullptr );
    return utf8;
}

// module+offset of @p address
std::string sModuleOf( const void* const address )
{
    HMODULE module = nullptr;
    if ( !GetModuleHandleExW(
             GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
             static_cast<LPCWSTR>( address ), &module ) )
        return fmt::format( "?{}", address );
    char path[MAX_PATH] = {};
    GetModuleFileNameA( module, path, MAX_PATH );
    const char* name = strrchr( path, '\\' );
    return fmt::format(
        "{}+0x{:x}", name ? name + 1 : path, (unsigned long long)( (const char*)address - (const char*)module ) );
}

// RPC call this thread serves now: client process, interface, method
std::string sCurrentRpcCall()
{
    RPC_CALL_ATTRIBUTES_V2_W attrs{};
    attrs.Version = 2;
    attrs.Flags = RPC_QUERY_CLIENT_PID;
    if ( const RPC_STATUS status = RpcServerInqCallAttributesW( nullptr, &attrs ); status != RPC_S_OK )
        return fmt::format( "no RPC call (status {})", status );
    const auto pid = DWORD( reinterpret_cast<ULONG_PTR>( attrs.ClientPID ) );
    char image[MAX_PATH] = "?";
    if ( HANDLE process = OpenProcess( PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid ) )
    {
        DWORD size = MAX_PATH;
        QueryFullProcessImageNameA( process, 0, image, &size );
        CloseHandle( process );
    }
    return fmt::format(
        "client pid {} '{}', interface {}, method {}", pid, image, sInterfaceName( attrs.InterfaceUuid ), attrs.OpNum );
}

BOOL WINAPI sPostMessageWHook( const HWND hwnd, const UINT message, const WPARAM wParam, const LPARAM lParam )
{
    if ( message == WM_USER && hwnd )
    {
        char className[64] = {};
        GetClassNameA( hwnd, className, sizeof( className ) );
        if ( strcmp( className, "OleMainThreadWndClass" ) == 0 )
        {
            void* frames[40] = {};
            const USHORT count = RtlCaptureStackBackTrace( 1, 40, frames, nullptr );
            std::string stack;
            for ( USHORT i = 0; i < count; ++i )
                stack += ( i ? " < " : "" ) + sModuleOf( frames[i] );
            Logs::debug(
                "Message of COM to main thread posted by thread {}: {}; {}", GetCurrentThreadId(), sCurrentRpcCall(),
                stack );
        }
    }
    return sRealPostMessageW( hwnd, message, wParam, lParam );
}

// Replaces PostMessageW that @p moduleName imports - plain and delay-load imports, by name
void sPatchPostMessage( const wchar_t* const moduleName )
{
    auto* base = reinterpret_cast<BYTE*>( GetModuleHandleW( moduleName ) );
    if ( !base )
        return;
    const auto* nt =
        reinterpret_cast<const IMAGE_NT_HEADERS*>( base + reinterpret_cast<IMAGE_DOS_HEADER*>( base )->e_lfanew );
    auto patch = [base]( const IMAGE_THUNK_DATA* nameThunk, IMAGE_THUNK_DATA* slot )
    {
        for ( ; nameThunk->u1.AddressOfData; ++nameThunk, ++slot )
        {
            if ( IMAGE_SNAP_BY_ORDINAL( nameThunk->u1.Ordinal ) )
                continue;
            const auto* byName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>( base + nameThunk->u1.AddressOfData );
            if ( strcmp( reinterpret_cast<const char*>( byName->Name ), "PostMessageW" ) != 0 )
                continue;
            DWORD old = 0;
            VirtualProtect( &slot->u1.Function, sizeof( void* ), PAGE_READWRITE, &old );
            sPatchedSlots.emplace_back( &slot->u1.Function, slot->u1.Function );
            slot->u1.Function = reinterpret_cast<ULONG_PTR>( &sPostMessageWHook );
            VirtualProtect( &slot->u1.Function, sizeof( void* ), old, &old );
        }
    };
    const auto& imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if ( imports.VirtualAddress )
        for ( auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>( base + imports.VirtualAddress ); d->Name; ++d )
            if ( d->OriginalFirstThunk )
                patch(
                    reinterpret_cast<IMAGE_THUNK_DATA*>( base + d->OriginalFirstThunk ),
                    reinterpret_cast<IMAGE_THUNK_DATA*>( base + d->FirstThunk ) );
    const auto& delayed = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT];
    if ( delayed.VirtualAddress )
        for ( auto* d = reinterpret_cast<ImgDelayDescr*>( base + delayed.VirtualAddress ); d->rvaDLLName; ++d )
            if ( d->rvaINT && d->rvaIAT )
                patch(
                    reinterpret_cast<IMAGE_THUNK_DATA*>( base + d->rvaINT ),
                    reinterpret_cast<IMAGE_THUNK_DATA*>( base + d->rvaIAT ) );
}

// Message that comes after long sleep - 5 s without a frame - is what woke main thread
void sLogMessage( const char* const how, const HWND hwnd, const UINT message, const WPARAM wParam, const LPARAM lParam )
{
    const auto sinceFrameMs = sMsAgo( sTrace.frameAt, std::chrono::steady_clock::now() );
    if ( sinceFrameMs < 5000 )
        return;
    char className[128] = {};
    if ( hwnd )
        GetClassNameA( hwnd, className, sizeof( className ) );
    Logs::debug(
        "Message {} after {} ms without frame: 0x{:04x} to '{}', wParam 0x{:x}, lParam 0x{:x}", how, sinceFrameMs,
        message, className, (unsigned long long)wParam, (long long)lParam );
}

LRESULT CALLBACK sOnGetMessage( const int code, const WPARAM wParam, const LPARAM lParam )
{
    if ( code == HC_ACTION && wParam == PM_REMOVE )
    {
        const auto* msg = reinterpret_cast<const MSG*>( lParam );
        sLogMessage( "posted", msg->hwnd, msg->message, msg->wParam, msg->lParam );
    }
    return CallNextHookEx( nullptr, code, wParam, lParam );
}

LRESULT CALLBACK sOnCallWndProc( const int code, const WPARAM wParam, const LPARAM lParam )
{
    if ( code == HC_ACTION )
    {
        const auto* cwp = reinterpret_cast<const CWPSTRUCT*>( lParam );
        sLogMessage( wParam ? "sent by other thread" : "sent", cwp->hwnd, cwp->message, cwp->wParam, cwp->lParam );
    }
    return CallNextHookEx( nullptr, code, wParam, lParam );
}

// Main thread only: hooks of its messages
void sHookWindows()
{
    sGetMessageHook = SetWindowsHookExW( WH_GETMESSAGE, sOnGetMessage, nullptr, GetCurrentThreadId() );
    sCallWndProcHook = SetWindowsHookExW( WH_CALLWNDPROC, sOnCallWndProc, nullptr, GetCurrentThreadId() );
    sRealPostMessageW =
        reinterpret_cast<PostMessageWFn>( GetProcAddress( GetModuleHandleW( L"user32.dll" ), "PostMessageW" ) );
    for ( const wchar_t* module : { L"combase.dll", L"ole32.dll", L"windows.storage.dll" } )
        sPatchPostMessage( module );
    Logs::info( "Test of inactivity: messages hooked, PostMessageW replaced in {} slot(s)", sPatchedSlots.size() );
}

void sUnhookWindows()
{
    for ( const auto& [slot, original] : sPatchedSlots )
    {
        DWORD old = 0;
        VirtualProtect( slot, sizeof( void* ), PAGE_READWRITE, &old );
        *slot = original;
        VirtualProtect( slot, sizeof( void* ), old, &old );
    }
    sPatchedSlots.clear();
    if ( sGetMessageHook )
        UnhookWindowsHookEx( sGetMessageHook );
    if ( sCallWndProcHook )
        UnhookWindowsHookEx( sCallWndProcHook );
    sGetMessageHook = sCallWndProcHook = nullptr;
}

#endif // _WIN32

#endif // TEST_INACTIVITY

} // namespace

LastActivityTime::LastActivityTime()
{
    sInstance = this;
}

LastActivityTime::~LastActivityTime()
{
    sInstance = nullptr;
}

LastActivityTime* LastActivityTime::instance()
{
    return sInstance;
}

void LastActivityTime::init( MR::Viewer* _viewer )
{
    MR::ViewerPlugin::init( _viewer );
    MR::MultiListener<MR::PreDrawListener>::connect( viewer );
    // frames of own events - what the background brings, pings of waited requests, responses nobody draws - are not
    // user's activity
    Threading::setOwnEventHandler(
        [this]
        {
#ifdef TEST_INACTIVITY
            sTrace.ownEventAt = std::chrono::steady_clock::now().time_since_epoch().count();
#endif
            skipCaseActivityFrames();
        } );
#ifdef TEST_INACTIVITY
    sConnectInput( *viewer );
#ifdef _WIN32
    sHookWindows();
#endif
#endif

    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::CaseOpened )
            {
                resetCaseActivityTime_( true );
            }
            else if ( event.type() == Event::Type::CaseClosed )
            {
                resetCaseActivityTime_( false );
            }
        } );
}

void LastActivityTime::shutdown()
{
    Threading::setOwnEventHandler( {} );
#ifdef TEST_INACTIVITY
    sInputConnections.clear();
#ifdef _WIN32
    sUnhookWindows();
#endif
#endif
    dataConnection_.disconnect();
    MR::MultiListener<MR::PreDrawListener>::disconnect();
}

void LastActivityTime::preDraw_()
{
    const auto now = std::chrono::system_clock::now();
    lastActivityTimeCount_ = now.time_since_epoch().count();
    const auto caseLastActivityTime = toTimePoint_( caseLastActivityTimeCount_ );
#ifdef TEST_INACTIVITY
    // taken on every frame, so that a change of the window is seen
    const auto frameState = sFrameState( viewer->window );
#endif
    if ( caseLastActivityTime )
    {
        const auto durationInSeconds =
            std::chrono::duration_cast<std::chrono::seconds>( now - *caseLastActivityTime ).count();
        if ( skipFrames_ > 0 )
        {
            --skipFrames_;
#ifdef TEST_INACTIVITY
            sLogFrame(
                durationInSeconds >= sGetMinCaseInactivityTimeForReportInSeconds(),
                fmt::format(
                    "Own frame skipped at {} s idle: {} skips left, {}", durationInSeconds, skipFrames_.load(),
                    frameState ) );
#endif
            return;
        }
        const bool longIdle = durationInSeconds >= sGetMinCaseInactivityTimeForReportInSeconds();
#ifdef TEST_INACTIVITY
        sLogFrame( longIdle, fmt::format( "Activity frame after {} s idle: {}", durationInSeconds, frameState ) );
#endif
        if ( longIdle )
            Logs::metric( "case_idle_current_duration", (float)durationInSeconds );
        caseLastActivityTimeCount_ = now.time_since_epoch().count();
    }
}

void LastActivityTime::skipCaseActivityFrames( int skipFrames )
{
    skipFrames_ += skipFrames;
}

void LastActivityTime::redrawWithoutActivity( const int frames )
{
    if ( sInstance )
        sInstance->skipCaseActivityFrames( frames );
    auto& viewer = MR::getViewerInstance();
    viewer.incrementForceRedrawFrames( frames, true );
    viewer.postEmptyEvent();
}

void LastActivityTime::resetCaseActivityTime_( const bool caseOpened )
{
    if ( caseOpened )
    {
        caseLastActivityTimeCount_ = std::chrono::system_clock::now().time_since_epoch().count();
        skipFrames_ = 0;
    }
    else
        caseLastActivityTimeCount_ = 0;
}

MRVIEWER_PLUGIN_REGISTRATION( LastActivityTime )
