#include "MainThread.h"

#include "Threading.h"

#include "Utils/FatalErrors.h"

#include "MRMesh/MRProgressCallback.h"
#include "MRPch/MRTBB.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRViewerInstance.h"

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

std::atomic<bool> sStopRequested = false;

// Set on the main thread, called from any
std::mutex sOwnEventHandlerMutex;
std::function<void()> sOwnEventHandler;

} // namespace

namespace Threading
{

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
        MR::CommandLoop::appendCommand( std::move( command ) );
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
            const auto& viewer = MR::getViewerInstance();
            return viewer.isLaunched() && viewer.getLaunchParams().startEventLoop;
        }
    case Kind::OwnQueue:
        return true;
    }
    MLHelpers::fatalError( "MainThread of no known kind" );
}

void MainThread::wake() const
{
    if ( kind_ == Kind::Viewer )
        MR::Viewer::instanceRef().postEmptyEvent();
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
    std::lock_guard lock( sOwnEventHandlerMutex );
    sOwnEventHandler = std::move( handler );
}

void notifyOwnEvent()
{
    std::function<void()> ownEventHandler;
    {
        std::lock_guard lock( sOwnEventHandlerMutex );
        ownEventHandler = sOwnEventHandler;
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
    sStopRequested = true;
}

bool stopRequested()
{
    return sStopRequested;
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
