#include "MainThread.h"

#include "Threading.h"

#include "Utils/FatalErrors.h"

#include "MRMesh/MRProgressCallback.h"
#include "MRPch/MRTBB.h"

#if defined( __EMSCRIPTEN__ ) && defined( __EMSCRIPTEN_PTHREADS__ )
#include <emscripten/threading.h>
#endif

#include <atomic>
#include <future>
#include <mutex>
#include <thread>

namespace
{

constexpr std::chrono::minutes cLongWait{ 1 };

// Loop of main thread, installed once and never destroyed: background may post among statics at very end
std::atomic<Threading::IMainLoop*> gMainLoop = nullptr;

Threading::IMainLoop& sMainLoop()
{
    auto* loop = gMainLoop.load();
    if ( !loop )
        MLHelpers::fatalError( "A command for the main thread before its loop is installed (installMainLoop)" );
    return *loop;
}

// Handler of own events: set on the main thread, called from any
struct OwnEvents
{
    std::mutex mutex;
    std::function<void()> handler;
};

OwnEvents gOwnEvents;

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

// Beside Background, not in it: read after it has ended too
std::atomic<bool> gStopRequested = false;

} // namespace

namespace Threading
{

void installMainLoop( std::shared_ptr<IMainLoop> loop )
{
    if ( !loop )
        MLHelpers::fatalError( "installMainLoop: no loop given" );
    if ( gMainLoop.load() )
        MLHelpers::fatalError( "installMainLoop: main thread has its loop already" );
    static const auto* const installed = new std::shared_ptr<IMainLoop>( std::move( loop ) );
    gMainLoop = installed->get();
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
    const auto* loop = gMainLoop.load();
    return loop && loop->isMainThread();
#endif
}

QueueMainLoop::QueueMainLoop() : owner_( std::this_thread::get_id() )
{}

void QueueMainLoop::post( std::function<void()> command )
{
    {
        std::unique_lock lock( mutex_ );
        commands_.push_back( std::move( command ) );
    }
    posted_.notify_one();
}

bool QueueMainLoop::isMainThread() const
{
    return std::this_thread::get_id() == owner_;
}

void QueueMainLoop::drain( const std::chrono::milliseconds timeout )
{
    if ( !isMainThread() )
        MLHelpers::fatalError( "QueueMainLoop::drain called off the thread that owns the queue" );

    std::deque<std::function<void()>> commands;
    {
        std::unique_lock lock( mutex_ );
        posted_.wait_for( lock, timeout, [this] { return !commands_.empty(); } );
        commands.swap( commands_ );
    }
    for ( auto& command : commands )
        command();
}

namespace MainThread
{

void post( std::function<void()> command )
{
    sMainLoop().post( std::move( command ) );
}

void postOwn( std::function<void()> command )
{
    // only loop that draws window draws frame for command: told elsewhere, frame of user would be skipped
    auto& loop = sMainLoop();
    if ( loop.drawsWindow() )
        notifyOwnEvent();
    loop.post( std::move( command ) );
}

void runAndWait( const std::function<void()>& command )
{
    if ( isMainThread() )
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

bool isLoopRunning()
{
    const auto* loop = gMainLoop.load();
    return loop && loop->isRunning();
}

bool drawsWindow()
{
    const auto* loop = gMainLoop.load();
    return loop && loop->isRunning() && loop->drawsWindow();
}

void wake()
{
    if ( auto* loop = gMainLoop.load() )
        loop->wake();
}

} // namespace MainThread

void setOwnEventHandler( std::function<void()> handler )
{
    std::lock_guard lock( gOwnEvents.mutex );
    gOwnEvents.handler = std::move( handler );
}

void notifyOwnEvent()
{
    std::function<void()> ownEventHandler;
    {
        std::lock_guard lock( gOwnEvents.mutex );
        ownEventHandler = gOwnEvents.handler;
    }
    if ( ownEventHandler )
        ownEventHandler();
}

void runInBackgroundImpl( std::function<void()> work, const bool own )
{
    if ( isSingleThread() )
    {
        if ( own )
            MainThread::postOwn( std::move( work ) );
        else
            MainThread::post( std::move( work ) );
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
