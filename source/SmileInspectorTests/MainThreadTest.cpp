#include "TestMainLoop.h"

#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/Threading.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

namespace Threading
{

namespace
{

constexpr std::chrono::milliseconds cDrainStep{ 10 };
constexpr std::chrono::seconds cGiveUpAfter{ 10 };

// Runs what is posted to main thread, this one, until @p done or test gives up
void sDrainUntil( const std::atomic_bool& done )
{
    const auto giveUpAt = std::chrono::steady_clock::now() + cGiveUpAfter;
    while ( !done && std::chrono::steady_clock::now() < giveUpAt )
        testMainLoop()->drain( cDrainStep );
}

} // namespace

TEST( SmileInspectorTests_MainThread, QueueDrawsNoWindow )
{
    EXPECT_TRUE( MainThread::isLoopRunning() );
    EXPECT_FALSE( MainThread::drawsWindow() );
}

TEST( SmileInspectorTests_MainThread, QueueRunsWhatWorkerPostedOnlyWhenDrained )
{
    std::atomic_bool ran = false;
    std::thread::id ranOn;
    std::thread worker(
        [&]()
        {
            MainThread::post(
                [&]()
                {
                    ranOn = std::this_thread::get_id();
                    ran = true;
                } );
        } );
    worker.join();
    EXPECT_FALSE( ran );

    drainTestMainLoop();
    EXPECT_TRUE( ran );
    EXPECT_EQ( ranOn, std::this_thread::get_id() );
}

TEST( SmileInspectorTests_MainThread, RunAndWaitFromWorkerWaitsForDrain )
{
    std::atomic_bool workerDone = false;
    int value = 0;
    std::thread::id ranOn;
    std::thread worker(
        [&]()
        {
            MainThread::runAndWait(
                [&]()
                {
                    value = 42;
                    ranOn = std::this_thread::get_id();
                } );
            workerDone = true;
        } );
    sDrainUntil( workerDone );
    worker.join();

    EXPECT_TRUE( workerDone );
    EXPECT_EQ( value, 42 );
    EXPECT_EQ( ranOn, std::this_thread::get_id() );
}

TEST( SmileInspectorTests_MainThread, RunAndWaitOnMainThreadRunsAtOnce )
{
    bool ran = false;
    MainThread::runAndWait( [&ran]() { ran = true; } );
    EXPECT_TRUE( ran );
}

TEST( SmileInspectorTests_MainThread, RunInBackgroundWorksOffMainAndAnswersOnIt )
{
    std::atomic_bool finished = false;
    std::thread::id workOn;
    std::thread::id doneOn;
    std::string result;
    runInBackground(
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
    sDrainUntil( finished );

    EXPECT_TRUE( finished );
    EXPECT_EQ( result, "done" );
    EXPECT_NE( workOn, std::this_thread::get_id() );
    EXPECT_EQ( doneOn, std::this_thread::get_id() );
}

} // namespace Threading
