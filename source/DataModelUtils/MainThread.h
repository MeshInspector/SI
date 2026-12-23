#pragma once

#include "exports.h"

#include "MRMesh/MRMeshFwd.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>

namespace Threading
{

// Loop of process's main thread, as its host runs it: window of viewer in application with one
class IMainLoop
{
public:
    virtual ~IMainLoop() = default;

    virtual void post( std::function<void()> command ) = 0;
    // Command posted now runs soon, so thread may wait for its answer
    virtual bool isRunning() const = 0;
    // Window draws frame and its handlers look at what has come - response that arrived while it slept
    virtual void wake() = 0;
    virtual bool isMainThread() const = 0;
    // Draws window each turn: its thread may not stand still, and command it runs costs frame
    virtual bool drawsWindow() const { return false; }
};

// Installs @p loop of main thread once, at start, before any window opens; what was posted to it earlier goes there
// now. Window of application installs it (AppUtils::ViewerSetupBase), console its queue (ConsoleTask::Loop)
DATAMODELUTILS_API void installMainLoop( std::shared_ptr<IMainLoop> loop );

// Loop of console: queue of its own, drained by thread that made it
class QueueMainLoop : public IMainLoop
{
public:
    DATAMODELUTILS_API QueueMainLoop();

    DATAMODELUTILS_API void post( std::function<void()> command ) override;
    bool isRunning() const override { return true; }
    void wake() override {}
    DATAMODELUTILS_API bool isMainThread() const override;

    // On its thread only: runs what has been posted, waiting up to @p timeout for something if empty
    DATAMODELUTILS_API void drain( const std::chrono::milliseconds timeout );
private:
    std::thread::id owner_;
    std::mutex mutex_;
    std::condition_variable posted_;
    std::deque<std::function<void()>> commands_;
};

// How work gets onto the main thread. Whoever owns the loop of that thread hands this down, so that code below
// does not have to know whether a viewer runs it, a console loop of its own, or nothing at all.
class MainThread
{
public:
    // nothing to hand over to: a command runs right where it is posted - tests and callers with no background work
    MainThread() = default;

    // through @p loop not installed for process - console's queue, tests
    explicit MainThread( std::shared_ptr<IMainLoop> loop ) : kind_( Kind::Loop ), loop_( std::move( loop ) ) {}

    // through loop installMainLoop was given - window of application, --run mode included. Posted before install
    // waits for it; dropped once process declared it runs without one (setMainThreadWithoutLoop)
    DATAMODELUTILS_API static MainThread viewer();
    static MainThread inPlace() { return {}; }

    DATAMODELUTILS_API void post( std::function<void()> command ) const;
    // post() of what the background hands over with nobody watching - a renewed token among it: the frame the viewer
    // draws for it is told to the handler of own events, or a case left alone never reaches the inactivity that closes
    // it
    DATAMODELUTILS_API void postOwn( std::function<void()> command ) const;
    // Runs @p command on the main thread and waits for it; on the main thread itself runs it at once. A wait that
    // drags on is logged once a minute: the queue of the main thread is not being drained
    DATAMODELUTILS_API void runAndWait( const std::function<void()>& command ) const;
    // True where a loop reads this main thread's queue over and over, so that a command left there is run soon and a
    // thread may wait for its answer: the viewer's once it is launched with its event loop - launched with
    // -noEventLoop, it reads queue once at launch -, console's queue always, as its owner drains it; in place
    // there is no queue
    DATAMODELUTILS_API bool isLoopRunning() const;
    // Loop runs and draws window: its thread may not stand still waiting
    DATAMODELUTILS_API bool drawsWindow() const;
    // Wakes the loop of the viewer, so that it draws a frame and its handlers look at what has come - a response that
    // arrived while it slept. The other kinds have no frames to draw: nothing happens
    DATAMODELUTILS_API void wake() const;

    bool isInPlace() const { return kind_ == Kind::InPlace; }
private:
    enum class Kind
    {
        InPlace,
        Viewer,
        Loop
    };

    bool isOnMainThread_() const;
    // Loop this kind posts to; none in place and before install
    IMainLoop* currentLoop_() const;

    Kind kind_ = Kind::InPlace;
    std::shared_ptr<IMainLoop> loop_;
};

// The handler told of every frame of the viewer drawn for an own event - what the background brings, the pings of a
// wait, a response nobody draws - so that it is not taken for user's activity; empty to remove. Set once by whoever
// counts activity (LastActivityTime)
DATAMODELUTILS_API void setOwnEventHandler( std::function<void()> handler );
// Tells that handler that the next frame of the viewer is drawn for an own event, not for the user
DATAMODELUTILS_API void notifyOwnEvent();

// Puts @p work on a worker of the background DataModelUtils keeps; what still runs when the application ends is
// waited for then. Single-threaded wasm: posts it to the main thread instead - with @p own by postOwn, its frame not
// user's activity. Use runInBackground
DATAMODELUTILS_API void runInBackgroundImpl(
    const MainThread& mainThread, std::function<void()> work, const bool own = false );

// The application is ending: background work not started yet is not started, results are not handed to the main
// thread any more, and what waits long - a request, a pause between attempts, a job of a service - gives up when it
// asks stopRequested. Never undone
DATAMODELUTILS_API void requestStop();
DATAMODELUTILS_API bool stopRequested();
// Waits until the background work of runInBackground has ended - after requestStop, so that it ends soon.
// AppStatePlugin calls both at shutdown, while what the work uses still stands; an application without it calls them
// on its own way out, or its work is waited for only among the statics at the very end
DATAMODELUTILS_API void waitBackground();
// @p progressCb that also says stop once the application is ending: a long work given it - a job of a service, a
// computation in the background - is cancelled as by the user. An empty one is stopped by the ending alone
DATAMODELUTILS_API MR::ProgressCallback stoppable( MR::ProgressCallback progressCb );

// Does @p work in the background and hands its result to @p onDone on the main thread; returns at once.
// The single-threaded wasm has no worker: both run on the main thread, in a later frame. InPlace runs both now
template <typename Work, typename OnDone>
void runInBackground( const MainThread& mainThread, Work work, OnDone onDone )
{
    using Result = std::invoke_result_t<Work&>;
    if ( mainThread.isInPlace() )
    {
        onDone( work() );
        return;
    }
    runInBackgroundImpl(
        mainThread,
        [mainThread, work = std::move( work ), onDone = std::move( onDone )]() mutable
        {
            // the application is ending: nothing new starts, and no result goes to a main thread winding down
            if ( stopRequested() )
                return;
            // shared: a command posted to the main thread is copied, a result need not be
            auto result = std::make_shared<Result>( work() );
            if ( stopRequested() )
                return;
            mainThread.post( [onDone, result]() mutable { onDone( std::move( *result ) ); } );
        } );
}

// Does @p work in the background and hands nothing back: no command goes to the main thread, no frame is drawn for it.
// Single-threaded wasm posts it to the main thread as own event - its frame is not user's activity; InPlace runs it now
template <typename Work>
void runInBackground( const MainThread& mainThread, Work work )
{
    if ( mainThread.isInPlace() )
    {
        work();
        return;
    }
    runInBackgroundImpl(
        mainThread,
        [work = std::move( work )]() mutable
        {
            // the application is ending: nothing new starts
            if ( !stopRequested() )
                work();
        },
        /*own=*/true );
}

} // namespace Threading
