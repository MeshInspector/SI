#include "MobileTooltipTimeout.h"

#include "UIUtils.h" // ImGuiHelpers::isMobileBrowser

#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "MRMesh/MRConfig.h"

#include "imgui.h"
#include "imgui_internal.h" // ImGuiContext::HoveredId / HoveredIdPreviousFrame

#ifdef __EMSCRIPTEN__
#include <emscripten/em_asm.h> // MAIN_THREAD_ASYNC_EM_ASM
#endif

namespace
{
// Schedule one guaranteed frame at the deadline so preDraw_ notices
// expiry even when the main loop is idle. Calls the existing JS-side
// `postEmptyEvent(timerMs, forceFrames)` from reset_events.js:57, which
// is a plain setTimeout + Module.ccall('emsPostEmptyEvent'). Preferred
// over `emscripten_async_call` because that helper is unreliable in
// asyncify+pthreads builds — the JS setTimeout path stays on the browser
// main thread and doesn't fight the asyncify unwind. MAIN_THREAD_ASYNC
// dispatch mirrors the pattern already used in RemoteController.cpp:261.
void sScheduleWakeUpFrame( int timeoutMs )
{
#ifdef __EMSCRIPTEN__
// Emscripten inline JS uses $0 argument syntax by design.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"
    // forceFrames=2: the first forced frame flips suppressHover_ in preDraw_
    // AND applies the MousePos/HoveredId scrub on the same pass (deadline is
    // checked before the suppress block below). Second frame is belt-and-
    // suspenders in case some other listener re-poked HoveredId between.
    MAIN_THREAD_ASYNC_EM_ASM( { postEmptyEvent( $0, 2 ); }, timeoutMs );
#pragma clang diagnostic pop
#else
    (void)timeoutMs;
#endif
}
} // namespace

void MobileTooltipTimeout::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );
    // Connect at the front of the signals2 slot list so we see MouseUp/Down
    // before the ImGuiMenu handler consumes the event on a widget hit —
    // otherwise Up/Down never reaches us for taps on ImGui buttons.
    MR::MultiListener<
        MR::MouseUpListener, MR::MouseDownListener, MR::MouseMoveListener, MR::TouchStartListener, MR::TouchEndListener,
        MR::TouchMoveListener, MR::PreDrawListener>::connect( viewer_, 0, boost::signals2::at_front );

    // FontScaleMain is set in preDraw_ (per-frame) rather than here — MR's
    // color-theme apply after our init calls `style.ScaleAllSizes(...)` and
    // touches `style.FontScaleDpi`, which can perturb font scaling in ways
    // that mask a one-shot init value. Per-frame set is authoritative.
}

void MobileTooltipTimeout::shutdown()
{
    MR::MultiListener<
        MR::MouseUpListener, MR::MouseDownListener, MR::MouseMoveListener, MR::TouchStartListener, MR::TouchEndListener,
        MR::TouchMoveListener, MR::PreDrawListener>::disconnect();
    MR::ViewerPlugin::shutdown();
}

bool MobileTooltipTimeout::onMouseUp_( MR::MouseButton, int )
{
    // Auto-hide only where there is no natural un-hover event — i.e. when the
    // user has no mouse. On a real mouse the tooltip disappears the moment
    // the cursor leaves the widget, so no timer is needed.
    if ( !PlatformUI::hasMouse() )
    {
        // Config read on each up-event so a live config-reload picks up new
        // values without restart. Cheap — this fires only per user tap.
        const auto timeoutSec = MLHelpers::getConfig<float, "technical.MobileTooltipTimeoutSec">();
        const auto timeoutMs = int( timeoutSec * 1000.f );
        wakeAt_ = std::chrono::steady_clock::now() + std::chrono::milliseconds( timeoutMs );
        // +32ms margin so the forced frame lands strictly after the deadline,
        // never a hair before it (would waste the wake and leave the tooltip).
        sScheduleWakeUpFrame( timeoutMs + 32 );
    }
    return false;
}

bool MobileTooltipTimeout::onMouseDown_( MR::MouseButton, int )
{
    // Fresh interaction — abandon any pending hide and lift the suppress so
    // the tooltip can naturally show for the new tap. Next MouseUp re-arms.
    wakeAt_.reset();
    suppressHover_ = false;
    return false;
}

bool MobileTooltipTimeout::onMouseMove_( int, int )
{
    // Real pointer motion means the user is engaging again — release the
    // hover-suppress so tooltips can appear on whatever they hover next.
    // We intentionally do NOT reset the deadline here: on desktop, GLFW
    // reports micro-motion frequently and resetting would prevent the
    // deadline from ever passing.
    suppressHover_ = false;
    return false;
}

bool MobileTooltipTimeout::onTouchStart_( int, int, int )
{
    // Same semantics as onMouseDown_ — a fresh tap should let the tooltip
    // appear again and cancel any pending hide.
    wakeAt_.reset();
    suppressHover_ = false;
    return false;
}

bool MobileTooltipTimeout::onTouchEnd_( int, int, int )
{
    // Same semantics as onMouseUp_. hasMouse-gated so a device with both a
    // mouse and a touchscreen (2-in-1 laptops) doesn't arm the timer on
    // stylus/finger interactions when the user is otherwise mouse-driven.
    if ( !PlatformUI::hasMouse() )
    {
        const auto timeoutSec = MLHelpers::getConfig<float, "technical.MobileTooltipTimeoutSec">();
        const auto timeoutMs = int( timeoutSec * 1000.f );
        wakeAt_ = std::chrono::steady_clock::now() + std::chrono::milliseconds( timeoutMs );
        sScheduleWakeUpFrame( timeoutMs + 32 );
    }
    return false;
}

bool MobileTooltipTimeout::onTouchMove_( int, int, int )
{
    // Same semantics as onMouseMove_.
    suppressHover_ = false;
    return false;
}

void MobileTooltipTimeout::preDraw_()
{
    // Global mobile font uplift. Written every frame because MR's color-theme
    // apply touches style.FontScaleDpi + ScaleAllSizes after init and any
    // one-shot value we set in init() can be masked by that. Per-frame write
    // is authoritative and cheap.
    //
    if ( ImGuiHelpers::isMobileBrowser() )
    {
        ImGui::GetStyle().FontScaleMain = MLHelpers::getConfig<float, "technical.MobileFontGlobalScale">();
    }

    // Deadline check FIRST — if the timer expired on this frame, flip
    // suppressHover_ so the block below actually applies the scrub on the
    // same pass. Reversed order (suppress-then-check) leaks the tooltip for
    // one whole frame, and if postEmptyEvent only forces one frame that
    // frame is the only chance we get before the loop goes idle again.
    if ( wakeAt_ && std::chrono::steady_clock::now() >= *wakeAt_ )
    {
        suppressHover_ = true;
        wakeAt_.reset();
    }

    // Persistent suppression — belt-and-suspenders across ImGui state:
    //   1. `io.MousePos` teleported off-screen so any subsequent
    //      IsItemHovered() hit test against widget rects returns false.
    //   2. `HoveredId` and `HoveredIdPreviousFrame` in the ImGui context
    //      cleared directly — tooltip logic reads HoveredIdPreviousFrame,
    //      so wiping it kills residual hover from the previous frame that
    //      MousePos alone doesn't touch.
    // Either alone can lose to a race with GLFW / widget-draw ordering;
    // together they cover the tooltip-kill surface reliably.
    if ( suppressHover_ )
    {
        ImGui::GetIO().MousePos = ImVec2( -FLT_MAX, -FLT_MAX );
        if ( ImGuiContext* ctx = ImGui::GetCurrentContext() )
        {
            ctx->HoveredId = 0;
            ctx->HoveredIdPreviousFrame = 0;
        }
    }
}

MRVIEWER_PLUGIN_REGISTRATION( MobileTooltipTimeout )
