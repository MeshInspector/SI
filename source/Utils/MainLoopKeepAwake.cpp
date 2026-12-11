#include "MainLoopKeepAwake.h"

#ifdef EMSCRIPTEN

#include "Logs.h"

#include <emscripten.h>
#ifdef __EMSCRIPTEN_PTHREADS__
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#endif

// clang-format off

// The main loop sleeps on setTimeout, and Chrome fires the timers of a tab hidden for five minutes once a minute.
// While the loop is held awake in a hidden tab, a worker counts the timeouts as well and its message wakes the page;
// the native timer stays as the fallback for a worker that fails or goes silent.
EM_JS(void, keep_main_loop_awake, (int delta), {
    let state = globalThis.siMainLoopKeepAwake;
    if (!state) {
        state = { holders: 0, lingerUntil: 0, worker: null, routed: new Map(), native: new Map(), nextId: 1000000000 };
        globalThis.siMainLoopKeepAwake = state;
        const nativeSetTimeout = globalThis.setTimeout;
        const nativeClearTimeout = globalThis.clearTimeout;
        const nativeClearInterval = globalThis.clearInterval;
        const remaining = (timer) => Math.max(0, timer.due - performance.now());
        // the holders are let go a few seconds late, so the commands that chain one operation to the next do not sleep
        const awake = () => (state.holders > 0 || performance.now() < state.lingerUntil) && document.hidden && state.worker;
        const fired = (id, timer) => {
            if (state.native.delete(id)) {
                timer.callback();
            } else if (state.routed.delete(id)) {
                if (state.worker)
                    state.worker.postMessage([id, -1]);
                timer.callback();
            }
        };
        const route = (id, timer) => {
            state.routed.set(id, timer);
            state.worker.postMessage([id, remaining(timer)]);
        };
        state.moveToWorker = () => {
            if (!awake())
                return;
            for (const [id, timer] of state.native)
                route(id, timer);
            state.native.clear();
        };
        const dropWorker = (err) => {
            if (!state.worker)
                return;
            console.warn("[KeepAwake] Timer worker failed, a hidden tab stays throttled:", err);
            state.worker = null;
        };
        try {
            const source =
                "const timers = new Map();" +
                "onmessage = (e) => {" +
                "  const [id, ms] = e.data;" +
                "  if (ms < 0) { clearTimeout(timers.get(id)); timers.delete(id); return; }" +
                "  timers.set(id, setTimeout(() => { timers.delete(id); postMessage(id); }, ms));" +
                "};";
            state.worker = new Worker(URL.createObjectURL(new Blob([source], { type: "text/javascript" })));
        } catch (err) {
            console.warn("[KeepAwake] No timer worker, a hidden tab stays throttled:", err);
        }
        if (state.worker) {
            state.worker.onmessage = (e) => {
                const timer = state.routed.get(e.data);
                if (timer) {
                    state.routed.delete(e.data);
                    nativeClearTimeout(timer.fallback);
                    timer.callback();
                }
            };
            state.worker.onerror = dropWorker;
            state.worker.onmessageerror = dropWorker;
        }
        globalThis.setTimeout = function (handler, ms, ...args) {
            if (typeof handler !== "function")
                return nativeSetTimeout.call(globalThis, handler, ms, ...args);
            const timer = {
                callback: () => handler.apply(globalThis, args),
                due: performance.now() + Math.max(0, Number(ms) || 0)
            };
            if (awake()) {
                const id = state.nextId++;
                timer.fallback = nativeSetTimeout(() => fired(id, timer), remaining(timer));
                route(id, timer);
                return id;
            }
            const id = nativeSetTimeout(() => fired(id, timer), remaining(timer));
            timer.fallback = id;
            state.native.set(id, timer);
            return id;
        };
        const clearWith = (nativeClear) => function (id) {
            const timer = state.routed.get(id);
            if (timer) {
                state.routed.delete(id);
                if (state.worker)
                    state.worker.postMessage([id, -1]);
                nativeClearTimeout(timer.fallback);
                return;
            }
            state.native.delete(id);
            nativeClear.call(globalThis, id);
        };
        globalThis.clearTimeout = clearWith(nativeClearTimeout);
        globalThis.clearInterval = clearWith(nativeClearInterval);
        document.addEventListener("visibilitychange", () => state.moveToWorker());
    }
    state.holders += delta;
    if (delta < 0 && state.holders === 0)
        state.lingerUntil = performance.now() + 3000;
    if (delta > 0)
        state.moveToWorker();
});

// clang-format on

namespace
{

// the JS above changes the page, so it runs on the main thread whatever thread the holder lives on
void sKeepMainLoopAwakeOnMainThread( const int delta )
{
#ifdef __EMSCRIPTEN_PTHREADS__
    if ( !emscripten_is_main_runtime_thread() )
    {
        const int proxied = emscripten_proxy_async(
            emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(),
            []( void* arg ) { keep_main_loop_awake( int( reinterpret_cast<intptr_t>( arg ) ) ); },
            reinterpret_cast<void*>( intptr_t( delta ) ) );
        if ( !proxied )
            Logs::warn( "MainLoopKeepAwake: the holder count change {} was not proxied to the main thread", delta );
        return;
    }
#endif
    keep_main_loop_awake( delta );
}

// installed at startup, so the timeouts the first holder finds pending are tracked already
[[maybe_unused]] const bool sInstalled = []
{
#ifdef __EMSCRIPTEN_PTHREADS__
    if ( !emscripten_is_main_runtime_thread() )
        return false;
#endif
    keep_main_loop_awake( 0 );
    return true;
}();

} // namespace

#endif // EMSCRIPTEN

namespace Utils
{

MainLoopKeepAwake::MainLoopKeepAwake()
{
#ifdef EMSCRIPTEN
    sKeepMainLoopAwakeOnMainThread( 1 );
#endif
}

MainLoopKeepAwake::~MainLoopKeepAwake()
{
#ifdef EMSCRIPTEN
    sKeepMainLoopAwakeOnMainThread( -1 );
#endif
}

} // namespace Utils
