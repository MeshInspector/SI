#include "MainThread.h"

#include "Threading.h"

#include "Utils/FatalErrors.h"

#include "MRMesh/MRProgressCallback.h"
#include "MRPch/MRTBB.h"

#if defined( __EMSCRIPTEN__ ) && defined( __EMSCRIPTEN_PTHREADS__ )
#include <emscripten/threading.h>
#endif

#include <atomic>
#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <thread>

namespace
{

constexpr std::chrono::minutes cLongWait{ 1 };

// The background of DataModelUtils. Made on first use and gone with the other statics at the end, waiting there for
// what still runs - as the steps of the workflow did with a task group each
struct Background
{
    ~Background() { tasks.wait(); }
    tbb::task_group tasks;
};

Background& sBackground()
{
    static Background background;
    return background;
}

// Loop of main thread: installed one, what waits for it before install, and whether it ever comes
struct MainLoopState
{
    // read without lock; written under mutex. Installed loop is never destroyed
    std::atomic<Threading::IMainLoop*> loop = nullptr;
    std::atomic<std::thread::id> threadWithoutLoop;

    std::mutex mutex;
    std::vector<std::function<void()>> pending;
    bool withoutLoop = false;
    bool pendingLogged = false;
    bool droppedLogged = false;
};

// Never destroyed: background may post among statics at very end
MainLoopState& sMainLoopState()
{
    static auto* state = new MainLoopState;
    return *state;
}

std::atomic<bool> gStopRequested = false;

// Set on the main thread, called from any
std::mutex gOwnEventHandlerMutex;
std::function<void()> gOwnEventHandler;

// Posts @p command to installed loop; before install keeps it for loop, in process without loop drops it
void sPostToMainLoop( std::function<void()> command )
{
    auto& state = sMainLoopState();
    if ( auto* loop = state.loop.load() )
    {
        loop->post( std::move( command ) );
        return;
    }
    std::unique_lock lock( state.mutex );
    if ( auto* loop = state.loop.load() )
    {
        lock.unlock();
        loop->post( std::move( command ) );
        return;
    }
    if ( !state.withoutLoop )
    {
        // once: application whose window installs no loop shows it here, its commands never run
        if ( !state.pendingLogged )
        {
            state.pendingLogged = true;
            Logs::warn( "A command for the main thread waits: no loop of it is installed yet" );
        }
        state.pending.push_back( std::move( command ) );
        return;
    }
    if ( !state.droppedLogged )
    {
        state.droppedLogged = true;
        Logs::warn( "A command for the main thread is dropped: this process runs no loop of it" );
    }
}

} // namespace

namespace Threading
{

void installMainLoop( std::unique_ptr<IMainLoop> loop )
{
    if ( !loop )
        MLHelpers::fatalError( "installMainLoop: no loop given" );
    auto& state = sMainLoopState();
    std::lock_guard lock( state.mutex );
    if ( state.loop.load() || state.withoutLoop )
        MLHelpers::fatalError( "installMainLoop: main thread has its loop already, or runs without one" );
    auto* installed = loop.release();
    for ( auto& command : state.pending )
        installed->post( std::move( command ) );
    state.pending.clear();
    state.loop = installed;
}

void setMainThreadWithoutLoop()
{
    auto& state = sMainLoopState();
    std::lock_guard lock( state.mutex );
    if ( state.loop.load() )
        MLHelpers::fatalError( "setMainThreadWithoutLoop: main thread has its loop already" );
    state.withoutLoop = true;
    state.pending.clear();
    state.threadWithoutLoop = std::this_thread::get_id();
}

bool isMainThread()
{
#if defined( __EMSCRIPTEN__ ) && defined( __EMSCRIPTEN_PTHREADS__ )
    // Not loop's answer: CommandLoop::getMainThreadId locks its mutex, and frame asking it under lock of event queue
    // deadlocks with worker posting command. Loop runs on browser thread, no PROXY_TO_PTHREAD
    return emscripten_is_main_browser_thread();
#elif defined( __EMSCRIPTEN__ )
    return true;
#else
    const auto& state = sMainLoopState();
    if ( const auto* loop = state.loop.load() )
        return loop->isMainThread();
    return state.threadWithoutLoop.load() == std::this_thread::get_id();
#endif
}

struct MainThread::Queue
{
    std::thread::id owner = std::this_thread::get_id();
    std::mutex mutex;
    std::condition_variable posted;
    std::deque<std::function<void()>> commands;
};

MainThread MainThread::viewer()
{
    MainThread res;
    res.kind_ = Kind::Viewer;
    return res;
}

MainThread MainThread::ownQueue()
{
    MainThread res;
    res.kind_ = Kind::OwnQueue;
    res.queue_ = std::make_shared<Queue>();
    return res;
}

void MainThread::post( std::function<void()> command ) const
{
    switch ( kind_ )
    {
    case Kind::InPlace:
        command();
        return;
    case Kind::Viewer:
        sPostToMainLoop( std::move( command ) );
        return;
    case Kind::OwnQueue:
        {
            {
                std::unique_lock lock( queue_->mutex );
                queue_->commands.push_back( std::move( command ) );
            }
            queue_->posted.notify_one();
            return;
        }
    }
    MLHelpers::fatalError( "MainThread of no known kind" );
}

void MainThread::runAndWait( const std::function<void()>& command ) const
{
    if ( isOnMainThread_() )
    {
        command();
        return;
    }

    auto done = std::make_shared<std::promise<void>>();
    auto future = done->get_future();
    post(
        [command, done]()
        {
            command();
            done->set_value();
        } );
    while ( future.wait_for( cLongWait ) != std::future_status::ready )
        Logs::warn( "A command for the main thread has waited for over a minute: is its queue drained?" );
}

void MainThread::drain( const std::chrono::milliseconds timeout ) const
{
    if ( kind_ != Kind::OwnQueue )
        MLHelpers::fatalError( "MainThread::drain is for a queue of its own" );
    if ( std::this_thread::get_id() != queue_->owner )
        MLHelpers::fatalError( "MainThread::drain called off the thread that owns the queue" );

    std::deque<std::function<void()>> commands;
    {
        std::unique_lock lock( queue_->mutex );
        queue_->posted.wait_for( lock, timeout, [this] { return !queue_->commands.empty(); } );
        commands.swap( queue_->commands );
    }
    for ( auto& command : commands )
        command();
}

void MainThread::postOwn( std::function<void()> command ) const
{
    // only the loop of the viewer draws a frame for a command: told elsewhere, a frame of the user would be skipped
    if ( kind_ == Kind::Viewer )
        notifyOwnEvent();
    post( std::move( command ) );
}

bool MainThread::isLoopRunning() const
{
    switch ( kind_ )
    {
    case Kind::InPlace:
        return false;
    case Kind::Viewer:
        {
            const auto* loop = sMainLoopState().loop.load();
            return loop && loop->isRunning();
        }
    case Kind::OwnQueue:
        return true;
    }
    MLHelpers::fatalError( "MainThread of no known kind" );
}

void MainThread::wake() const
{
    if ( kind_ != Kind::Viewer )
        return;
    if ( auto* loop = sMainLoopState().loop.load() )
        loop->wake();
}

bool MainThread::isOnMainThread_() const
{
    switch ( kind_ )
    {
    case Kind::InPlace:
        return true;
    case Kind::Viewer:
        return isMainThread();
    case Kind::OwnQueue:
        return std::this_thread::get_id() == queue_->owner;
    }
    MLHelpers::fatalError( "MainThread of no known kind" );
}

void setOwnEventHandler( std::function<void()> handler )
{
    std::lock_guard lock( gOwnEventHandlerMutex );
    gOwnEventHandler = std::move( handler );
}

void notifyOwnEvent()
{
    std::function<void()> ownEventHandler;
    {
        std::lock_guard lock( gOwnEventHandlerMutex );
        ownEventHandler = gOwnEventHandler;
    }
    if ( ownEventHandler )
        ownEventHandler();
}

void runInBackgroundImpl( const MainThread& mainThread, std::function<void()> work, const bool own )
{
    if ( isSingleThread() )
    {
        if ( own )
            mainThread.postOwn( std::move( work ) );
        else
            mainThread.post( std::move( work ) );
        return;
    }
    sBackground().tasks.run( std::move( work ) );
}

void requestStop()
{
    gStopRequested = true;
}

bool stopRequested()
{
    return gStopRequested;
}

void waitBackground()
{
    // the single threaded build keeps no worker: its work waits in the command loop, which is not run any more
    if ( isSingleThread() )
        return;
    sBackground().tasks.wait();
}

MR::ProgressCallback stoppable( MR::ProgressCallback progressCb )
{
    return [progressCb = std::move( progressCb )]( const float progress )
    {
        return !stopRequested() && MR::reportProgress( progressCb, progress );
    };
}

} // namespace Threading
