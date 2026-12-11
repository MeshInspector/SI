#include "TaskLoopTimer.h"

#ifdef __EMSCRIPTEN__
#include "FatalErrors.h"

#include <emscripten.h>
#include <emscripten/threading.h>
#else
#include "MRPch/MRTBB.h"
#endif

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace
{

#ifdef __EMSCRIPTEN__

// Main thread only: nothing here is locked
struct Entry
{
    std::function<bool()> callback;
    int periodMs = 0;
    bool cancelled = false;
};

using EntryPtr = std::shared_ptr<Entry>;

void sCheckMainThread()
{
    // emscripten_async_call from worker waits for event loop that worker never returns to
    if ( !emscripten_is_main_browser_thread() )
        MLHelpers::fatalError( "TaskLoopTimer is started and stopped on main thread in wasm" );
}

void sTick( void* arg )
{
    const std::unique_ptr<EntryPtr> holder( static_cast<EntryPtr*>( arg ) );
    const EntryPtr entry = *holder;
    if ( entry->cancelled )
        return;
    if ( !entry->callback() )
        entry->cancelled = true;
    // stop() called by callback itself has set it as well
    if ( entry->cancelled )
        return;
    emscripten_async_call( sTick, new EntryPtr( entry ), entry->periodMs );
}

#else

// All fields but callback and period are read and written under mutex of timer
struct Entry
{
    std::function<bool()> callback;
    std::chrono::milliseconds period{ 0 };
    std::chrono::steady_clock::time_point due;
    bool cancelled = false;
    bool calling = false; // callback is being called now
    std::thread::id caller; // by this thread
};

using EntryPtr = std::shared_ptr<Entry>;

// Timer of process: table of started loops and tbb task that serves them while table is not empty
class Timer
{
public:
    static Timer& instance()
    {
        // never destroyed: loop owned by static may be stopped after statics of this file are gone. Loop left
        // started at exit is not waited for - its owner stops it at shutdown, as with TaskLoop
        static auto* timer = new Timer;
        return *timer;
    }

    void add( const EntryPtr& entry )
    {
        std::lock_guard lock( mutex_ );
        entry->due = std::chrono::steady_clock::now() + entry->period;
        entries_.push_back( entry );
        if ( !serving_ )
        {
            serving_ = true;
            task_.run( [this] { serve_(); } );
        }
        wake_.notify_all();
    }

    void remove( const EntryPtr& entry )
    {
        std::unique_lock lock( mutex_ );
        entry->cancelled = true;
        std::erase( entries_, entry );
        wake_.notify_all();
        // stop() from callback itself: nobody to wait for
        if ( entry->calling && entry->caller != std::this_thread::get_id() )
            called_.wait( lock, [&entry] { return !entry->calling; } );
    }

    bool isStarted( const EntryPtr& entry )
    {
        std::lock_guard lock( mutex_ );
        return !entry->cancelled;
    }
private:
    Timer() = default;

    void serve_()
    {
        std::unique_lock lock( mutex_ );
        while ( true )
        {
            if ( entries_.empty() )
            {
                // left under lock: add() that comes next runs new task
                serving_ = false;
                return;
            }
            const EntryPtr next = *std::min_element(
                entries_.begin(), entries_.end(),
                []( const EntryPtr& l, const EntryPtr& r ) { return l->due < r->due; } );
            if ( std::chrono::steady_clock::now() < next->due )
            {
                // woken by deadline, by new loop or by removed one: table is looked at anew
                const auto due = next->due;
                wake_.wait_until( lock, due );
                continue;
            }

            next->calling = true;
            next->caller = std::this_thread::get_id();
            lock.unlock();
            const bool goOn = next->callback();
            lock.lock();
            next->calling = false;
            if ( !goOn && !next->cancelled )
            {
                next->cancelled = true;
                std::erase( entries_, next );
            }
            if ( !next->cancelled )
                next->due = std::chrono::steady_clock::now() + next->period;
            called_.notify_all();
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_; // table has changed
    std::condition_variable called_; // some callback has returned
    std::vector<EntryPtr> entries_;
    bool serving_ = false; // task is running or handed to tbb
    tbb::task_group task_;
};

#endif

} // namespace

namespace Utils
{

namespace Platform
{

struct TaskLoopTimer::Impl
{
    EntryPtr entry;
};

TaskLoopTimer::TaskLoopTimer() : impl_( std::make_unique<Impl>() )
{}

#ifdef __EMSCRIPTEN__

TaskLoopTimer::~TaskLoopTimer()
{
    // static one may be destroyed off main thread; tick still to come finds entry cancelled
    if ( impl_->entry )
        impl_->entry->cancelled = true;
}

void TaskLoopTimer::start( std::function<bool()> callback, const int periodMs )
{
    sCheckMainThread();
    if ( isStarted() )
        return;
    impl_->entry = std::make_shared<Entry>();
    impl_->entry->callback = std::move( callback );
    impl_->entry->periodMs = std::max( periodMs, 1 );
    emscripten_async_call( sTick, new EntryPtr( impl_->entry ), impl_->entry->periodMs );
}

void TaskLoopTimer::stop()
{
    sCheckMainThread();
    if ( impl_->entry )
        impl_->entry->cancelled = true;
}

bool TaskLoopTimer::isStarted() const
{
    return impl_->entry && !impl_->entry->cancelled;
}

#else

TaskLoopTimer::~TaskLoopTimer()
{
    stop();
}

void TaskLoopTimer::start( std::function<bool()> callback, const int periodMs )
{
    if ( isStarted() )
        return;
    impl_->entry = std::make_shared<Entry>();
    impl_->entry->callback = std::move( callback );
    impl_->entry->period = std::chrono::milliseconds( std::max( periodMs, 1 ) );
    Timer::instance().add( impl_->entry );
}

void TaskLoopTimer::stop()
{
    if ( impl_->entry )
        Timer::instance().remove( impl_->entry );
}

bool TaskLoopTimer::isStarted() const
{
    return impl_->entry && Timer::instance().isStarted( impl_->entry );
}

#endif

} // namespace Platform

} // namespace Utils
