#pragma once
#include "exports.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "MRViewer/MRViewerEventsListener.h"
#include "MRViewer/MRViewerPlugin.h"

#include <chrono>
#include <optional>

// SI-side workaround for sticky tooltips on touch/pen input. When no mouse is
// present, ImGui "hover" persists across a tap — touch has no natural
// un-hover event, so `IsItemHovered()` stays true after the pointer is
// released and MeshLib's RibbonButtonDrawer::drawTooltip_ keeps painting the
// tooltip indefinitely.
//
// Approach: after every MouseUp, remember an absolute wake deadline
// `now() + MobileTooltipTimeoutSec`. When a frame runs at or after that
// deadline, we teleport the ImGui cursor off-screen, which flips hover to
// false and the tooltip is torn down naturally. Any subsequent
// MouseDown/Move/Up resets the deadline so interactive gestures aren't cut
// short. On WASM we also nudge the event loop with a JS-side `setTimeout`
// via `MAIN_THREAD_ASYNC_EM_ASM(postEmptyEvent)` at arm time — otherwise
// the main loop can go idle (`MRViewer.cpp:596: emscripten_sleep`) and no
// frame ever runs to check the deadline. Using the existing `postEmptyEvent`
// JS helper (reset_events.js:57) sidesteps `emscripten_async_call`, which is
// unsafe under asyncify+pthreads.
//
// Timeout = 0 → tooltip vanishes ~1-2 frames after release (imperceptible on a
// quick tap; visible during a long hold). Timeout > 0 → visible for that many
// seconds, then hides. Requires `PlatformUI::hasMouse() == false` — on
// desktop with a real mouse the guard stays out of the way.
class MobileTooltipTimeout
  : public MR::ViewerPlugin,
    public MR::MultiListener<
        MR::MouseUpListener, MR::MouseDownListener, MR::MouseMoveListener, MR::TouchStartListener, MR::TouchEndListener,
        MR::TouchMoveListener, MR::PreDrawListener>
{
public:
    virtual void init( MR::Viewer* viewer ) override;
    virtual void shutdown() override;
private:
    // Mouse and touch each get their own path: on a real touch device
    // reset_events.js routes pointerType=="touch" through emsTouchEnd
    // *instead* of the GLFW mouseButtonFunc, so subscribing to mouse events
    // alone leaves the timer un-armed on a phone. Subscribing to both is
    // the correct fix — hasMouse-gated arming already guarantees we don't
    // double-fire on a hybrid device with both a mouse and a touchscreen.
    virtual bool onMouseUp_( MR::MouseButton btn, int modifiers ) override;
    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;
    virtual bool onMouseMove_( int x, int y ) override;
    virtual bool onTouchStart_( int id, int x, int y ) override;
    virtual bool onTouchEnd_( int id, int x, int y ) override;
    virtual bool onTouchMove_( int id, int x, int y ) override;
    virtual void preDraw_() override;

    // Absolute wall-clock deadline (steady_clock) at which to start
    // suppressing hover. Reset on MouseDown / TouchStart (fresh interaction).
    // std::nullopt = no arm. Chosen over a per-frame float decrement because
    // the WASM main loop stops issuing frames when idle — a decrement-based
    // countdown would never reach zero if the user stops interacting after a
    // tap, whereas one frame at any point past the deadline (even a much
    // later spurious wake) correctly detects expiry.
    std::optional<std::chrono::steady_clock::time_point> wakeAt_;
    // Once the deadline passes we don't just teleport once — we keep pushing
    // FLT_MAX every frame in preDraw_, otherwise GLFW's next mouse-move poll
    // restores the actual position and the tooltip re-appears (visible on
    // desktop, where the OS reports pointer position every frame). The
    // suppress is lifted by the first real user input (MouseDown / MouseMove
    // to a different position).
    bool suppressHover_ = false;
};
