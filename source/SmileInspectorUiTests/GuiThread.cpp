#include "GuiThread.h"

#include "MRViewer/MRCommandLoop.h"

#include <windows.h>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <thread>

namespace SmileInspectorUiTests
{

namespace
{
constexpr auto cPollInterval = std::chrono::milliseconds( 100 );
} // namespace

void exitNow( int code )
{
    std::fflush( stdout );
    std::fflush( stderr );
    Logs::flush();
    // Not std::_Exit alone: it goes through ExitProcess, which detaches every dll and, called from a worker while the
    // main thread draws, hangs the process after the result is in.
    TerminateProcess( GetCurrentProcess(), static_cast<UINT>( code ) );
    std::_Exit( code );
}

void runOnGui( std::function<void()> fn, std::chrono::milliseconds timeout )
{
    struct State
    {
        std::mutex mutex;
        std::condition_variable cv;
        bool done = false;
    };
    auto state = std::make_shared<State>();
    // Not runCommandFromGUIThread: it reports a dropped command with an exception, which is for python and MCP only.
    MR::CommandLoop::appendCommand(
        [state, fn = std::move( fn )]()
        {
            fn();
            {
                std::lock_guard lock( state->mutex );
                state->done = true;
            }
            state->cv.notify_all();
        },
        MR::CommandLoop::StartPosition::AfterWindowAppear );

    std::unique_lock lock( state->mutex );
    if ( state->cv.wait_for( lock, timeout, [&state] { return state->done; } ) )
        return;
    // The command is still queued, or running: returning would leave it with dangling references of the caller.
    std::fprintf(
        stderr, "UI test: the main thread did not run a command in %lld ms; the run ends here\n",
        static_cast<long long>( timeout.count() ) );
    exitNow( static_cast<int>( ExitCode::MainThreadStuck ) );
}

bool waitOnGui( std::function<bool()> condition, std::chrono::milliseconds timeout )
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for ( ;; )
    {
        // the main thread may be busy for as long as the caller agreed to wait: opening a case holds it for a while
        const auto left =
            std::chrono::duration_cast<std::chrono::milliseconds>( deadline - std::chrono::steady_clock::now() );
        bool holds = false;
        runOnGui(
            [&holds, &condition] { holds = condition(); }, std::max<std::chrono::milliseconds>( left, cGuiTimeout ) );
        if ( holds )
            return true;
        if ( std::chrono::steady_clock::now() >= deadline )
            return false;
        std::this_thread::sleep_for( cPollInterval );
    }
}

void skipFrames( int count )
{
    // every command wakes the event loop for a frame of its own, and each one waits for the previous to run
    for ( int i = 0; i < count; ++i )
        runOnGui( [] {} );
}

} // namespace SmileInspectorUiTests
