#include "DataModelUtils/MainThread.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

namespace Threading
{

namespace
{

constexpr std::chrono::milliseconds cDrainStep{ 10 };
constexpr std::chrono::seconds cGiveUpAfter{ 10 };

// Drains @p queue on this thread until @p done or test gives up
void sDrainUntil( QueueMainLoop& queue, const std::atomic_bool& done )
{
    const auto giveUpAt = std::chrono::steady_clock::now() + cGiveUpAfter;
    while ( !done && std::chrono::steady_clock::now() < giveUpAt )
        queue.drain( cDrainStep );
}

} // namespace

TEST( SmileInspectorTests_MainThread, ViewerWithoutLoopRunsNothing )
{
    // no window installs loop in tests: command neither runs on caller's thread nor counts as running loop
    const auto posted = std::make_shared<std::atomic_bool>( false );
    MainThread::viewer().post( [posted]() { *posted = true; } );
    EXPECT_FALSE( *posted );
    EXPECT_FALSE( MainThread::viewer().isLoopRunning() );
}

TEST( SmileInspectorTests_MainThread, InPlaceRunsAtOnce )
{
    const MainThread mainThread;
    bool posted = false;
    mainThread.post( [&posted]() { posted = true; } );
    EXPECT_TRUE( posted );

    int result = 0;
    runInBackground( mainThread, []() { return 7; }, [&result]( const int value ) { result = value; } );
    EXPECT_EQ( result, 7 );
}

TEST( SmileInspectorTests_MainThread, QueueDrawsNoWindow )
{
    const MainThread mainThread( std::make_shared<QueueMainLoop>() );
    EXPECT_TRUE( mainThread.isLoopRunning() );
    EXPECT_FALSE( mainThread.drawsWindow() );
}

TEST( SmileInspectorTests_MainThread, QueueRunsWhatWorkerPostedOnlyWhenDrained )
{
    const auto queue = std::make_shared<QueueMainLoop>();
    const MainThread mainThread( queue );
    std::atomic_bool ran = false;
    std::thread::id ranOn;
    std::thread worker(
        [&]()
        {
            mainThread.post(
                [&]()
                {
                    ranOn = std::this_thread::get_id();
                    ran = true;
                } );
        } );
    worker.join();
    EXPECT_FALSE( ran );

    queue->drain( cDrainStep );
    EXPECT_TRUE( ran );
    EXPECT_EQ( ranOn, std::this_thread::get_id() );
}

TEST( SmileInspectorTests_MainThread, RunAndWaitFromWorkerWaitsForDrain )
{
    const auto queue = std::make_shared<QueueMainLoop>();
    const MainThread mainThread( queue );
    std::atomic_bool workerDone = false;
    int value = 0;
    std::thread::id ranOn;
    std::thread worker(
        [&]()
        {
            mainThread.runAndWait(
                [&]()
                {
                    value = 42;
                    ranOn = std::this_thread::get_id();
                } );
            workerDone = true;
        } );
    sDrainUntil( *queue, workerDone );
    worker.join();

    EXPECT_TRUE( workerDone );
    EXPECT_EQ( value, 42 );
    EXPECT_EQ( ranOn, std::this_thread::get_id() );
}

TEST( SmileInspectorTests_MainThread, RunAndWaitOnMainThreadRunsAtOnce )
{
    const MainThread mainThread( std::make_shared<QueueMainLoop>() );
    bool ran = false;
    mainThread.runAndWait( [&ran]() { ran = true; } );
    EXPECT_TRUE( ran );
}

TEST( SmileInspectorTests_MainThread, RunInBackgroundWorksOffMainAndAnswersOnIt )
{
    const auto queue = std::make_shared<QueueMainLoop>();
    const MainThread mainThread( queue );
    std::atomic_bool finished = false;
    std::thread::id workOn;
    std::thread::id doneOn;
    std::string result;
    runInBackground(
        mainThread,
        [&workOn]()
        {
            workOn = std::this_thread::get_id();
            return std::string( "done" );
        },
        [&]( std::string value )
        {
            doneOn = std::this_thread::get_id();
            result = std::move( value );
            finished = true;
        } );
    sDrainUntil( *queue, finished );

    EXPECT_TRUE( finished );
    EXPECT_EQ( result, "done" );
    EXPECT_NE( workOn, std::this_thread::get_id() );
    EXPECT_EQ( doneOn, std::this_thread::get_id() );
}

} // namespace Threading
