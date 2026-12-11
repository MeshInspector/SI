#pragma once

#include <chrono>
#include <functional>

namespace SmileInspectorUiTests
{

/// Tests run on a worker thread while the application runs its event loop on the main thread: everything that
/// touches the UI or the application state is handed to the main thread through these.

constexpr auto cGuiTimeout = std::chrono::seconds( 30 );

/// What the runner exits with; 0 and 1 are gtest's own: all passed, some failed.
enum class ExitCode : int
{
    NotInitialized = 3, ///< the application never finished initializing - most often nobody is signed in
    NotCompleted = 4, ///< the application closed before the tests finished, e.g. the window was closed by hand
    MainThreadStuck = 5, ///< the main thread did not run a command in time: a native dialog nobody answers, a hang
};

/// Ends the process at once, the output and the log flushed; nothing queued on the main thread runs after it.
[[noreturn]] void exitNow( int code );

/// Runs `fn` on the main thread and waits for it. A main thread that does not get to it in time ends the process with
/// ExitCode::MainThreadStuck: the command cannot be taken back, and run later it would use what `fn` captured.
void runOnGui( std::function<void()> fn, std::chrono::milliseconds timeout = cGuiTimeout );

/// Waits until `condition`, evaluated on the main thread, holds. False on timeout. The main thread is given what is
/// left of `timeout` to evaluate it, cGuiTimeout at least, before it is taken for stuck as in runOnGui.
bool waitOnGui( std::function<bool()> condition, std::chrono::milliseconds timeout );

/// Lets the main thread draw `count` frames, so a press or a write is reflected in what is read next.
void skipFrames( int count );

} // namespace SmileInspectorUiTests
