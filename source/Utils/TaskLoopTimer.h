#pragma once
#include "exports.h"

#include <functional>
#include <memory>

namespace Utils
{

namespace Platform
{

// Light periodic task on shared timer of process: callback is called every period, first time one period after start,
// next time one period after previous call has ended. For callback that only checks something or posts command: it
// runs on thread of timer and holds every other task back meanwhile.
// Desktop: timer is one tbb task for all loops, sleeping till nearest deadline; it lives only while some loop is
// started. Wasm, both builds: no thread at all - deadline comes by emscripten_async_call, callback runs on main
// thread, and start / stop are for main thread only
class TaskLoopTimer
{
public:
    UTILS_API TaskLoopTimer();
    UTILS_API ~TaskLoopTimer(); // stops loop
    TaskLoopTimer( const TaskLoopTimer& ) = delete;
    TaskLoopTimer& operator=( const TaskLoopTimer& ) = delete;

    // Loop ends once @p callback returns false - loop it was called for: one started anew by callback itself goes on.
    // Does nothing while loop is started
    UTILS_API void start( std::function<bool()> callback, int periodMs );
    // No call comes after it. Call under way on another thread is waited for; called from callback itself, loop ends
    // when callback returns
    UTILS_API void stop();
    // False once stopped or once callback has returned false
    UTILS_API bool isStarted() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Platform

} // namespace Utils
