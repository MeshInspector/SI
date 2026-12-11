#include "Utils/MultithreadUtils.h"

#include <gtest/gtest.h>

#include <chrono>
#include <thread>

using namespace std::chrono_literals;

namespace Utils
{

namespace Multithread
{

// ---------------------------------------------------------------------
// Basic: notify success, wait receives the same value
// ---------------------------------------------------------------------
TEST( SmileInspectorTests_SyncPointTest, NotifiedValueIsReceived )
{
    SyncPoint<int> sp;

    std::thread worker(
        [sp]()
        {
            // simulate some work
            std::this_thread::sleep_for( 20ms );
            MR::Expected<int> value = 42;
            sp.notify( value );
        } );

    auto res = sp.wait( 500ms );
    worker.join();

    ASSERT_TRUE( res.has_value() );
    EXPECT_EQ( res.value(), 42 );
}

// ---------------------------------------------------------------------
// Error propagation: notify error, wait returns error
// ---------------------------------------------------------------------
TEST( SmileInspectorTests_SyncPointTest, NotifiedErrorIsReceived )
{
    SyncPoint<int> sp;

    const std::string errorMessage = "download failed";

    std::thread worker(
        [sp, errorMessage]()
        {
            std::this_thread::sleep_for( 20ms );
            MR::Expected<int> err = MR::unexpected( errorMessage );
            sp.notify( err );
        } );

    auto res = sp.wait( 500ms );
    worker.join();

    ASSERT_FALSE( res.has_value() );
    EXPECT_EQ( res.error(), errorMessage );
}

// ---------------------------------------------------------------------
// Timeout: no notify -> wait returns timeout error
// ---------------------------------------------------------------------
TEST( SmileInspectorTests_SyncPointTest, TimeoutWithoutNotify )
{
    SyncPoint<int> sp;

    auto res = sp.wait( 50ms );
    EXPECT_FALSE( res.has_value() );

    // Error text should contain word "Timeout"
    EXPECT_NE( res.error().find( "Timeout" ), std::string::npos );
}

// ---------------------------------------------------------------------
// Reset: second wait sees new value after reset+notify
// ---------------------------------------------------------------------
TEST( SmileInspectorTests_SyncPointTest, ResetClearsStateForNextWait )
{
    SyncPoint<int> sp;

    // First round: notify 10
    {
        MR::Expected<int> value = 10;
        sp.notify( value );
    }

    auto res1 = sp.wait( 200ms );
    ASSERT_TRUE( res1.has_value() );
    EXPECT_EQ( res1.value(), 10 );

    // Reset state
    sp.reset();

    // Second round: notify 99
    std::thread worker(
        [sp]()
        {
            std::this_thread::sleep_for( 20ms );
            MR::Expected<int> value = 99;
            sp.notify( value );
        } );

    auto res2 = sp.wait( 500ms );
    worker.join();

    ASSERT_TRUE( res2.has_value() );
    EXPECT_EQ( res2.value(), 99 );
}

// ---------------------------------------------------------------------
// Copies share state: notify on copy wakes wait on original
// ---------------------------------------------------------------------
TEST( SmileInspectorTests_SyncPointTest, CopiesShareTheSameState )
{
    SyncPoint<int> original;

    // Capture a copy by value inside lambda
    SyncPoint<int> copy = original;

    std::thread worker(
        [copy]()
        {
            std::this_thread::sleep_for( 20ms );
            MR::Expected<int> value = 7;
            copy.notify( value );
        } );

    auto res = original.wait( 500ms );
    worker.join();

    ASSERT_TRUE( res.has_value() );
    EXPECT_EQ( res.value(), 7 );
}

// ---------------------------------------------------------------------
// Works with void: notify success, wait returns Expected<void> success
// ---------------------------------------------------------------------
TEST( SmileInspectorTests_SyncPointTest, VoidSpecializationLikeUsage )
{
    SyncPoint<void> sp;

    std::thread worker(
        [sp]()
        {
            std::this_thread::sleep_for( 20ms );
            MR::Expected<void> ok; // default-constructed success
            sp.notify( ok );
        } );

    auto res = sp.wait( 500ms );
    worker.join();

    EXPECT_TRUE( res.has_value() );
}

// ---------------------------------------------------------------------
// Const SyncPoint in lambda: methods must be const-friendly
// ---------------------------------------------------------------------
TEST( SmileInspectorTests_SyncPointTest, ConstSyncPointInLambda )
{
    SyncPoint<int> sp;

    const SyncPoint<int> captured = sp;

    std::thread worker(
        [captured]()
        {
            std::this_thread::sleep_for( 20ms );
            MR::Expected<int> value = 123;
            captured.notify( value ); // notify should be const
        } );

    auto res = sp.wait( 500ms );
    worker.join();

    ASSERT_TRUE( res.has_value() );
    EXPECT_EQ( res.value(), 123 );
}

// ---------------------------------------------------------------------
// Multiple waiters: all wake after single notify (they all see same result)
// ---------------------------------------------------------------------
TEST( SmileInspectorTests_SyncPointTest, MultipleWaitersReceiveSameResult )
{
    SyncPoint<int> sp;

    MR::Expected<int> value = 5;

    std::thread worker(
        [sp, value]()
        {
            std::this_thread::sleep_for( 30ms );
            sp.notify( value );
        } );

    auto waiter = [&sp]()
    {
        auto res = sp.wait( 500ms );
        ASSERT_TRUE( res.has_value() );
        EXPECT_EQ( res.value(), 5 );
    };

    std::thread t1( waiter );
    std::thread t2( waiter );

    t1.join();
    t2.join();
    worker.join();
}

TEST( SmileInspectorTests_SyncPointTest, CopyInBlockDiesButOuterWaitsSuccessfully )
{
    SyncPoint<int> mainPoint;

    std::thread worker;

    {
        // localPoint shares the same internal state via shared_ptr
        SyncPoint<int> localPoint = mainPoint;

        // thread captures a copy of localPoint by value
        worker = std::thread(
            [localPoint]()
            {
                std::this_thread::sleep_for( 100ms );
                MR::Expected<int> value = 777;
                localPoint.notify( value );
            } );

        // localPoint is destroyed here but the thread still holds a copy
    } // end of scope, localPoint destroyed

    auto res = mainPoint.wait( 2s );
    worker.join();

    ASSERT_TRUE( res.has_value() );
    EXPECT_EQ( res.value(), 777 );
}

TEST( SmileInspectorTests_SyncPointTest, OwnerDiesButThreadCopyKeepsStateAlive )
{
    // syncForWait will live outside the inner scope
    SyncPoint<int> syncForWait;

    std::thread worker;

    {
        // syncForThread shares internal state with syncForWait
        SyncPoint<int> syncForThread = syncForWait;

        worker = std::thread(
            [syncForThread]()
            {
                std::this_thread::sleep_for( 100ms );
                MR::Expected<int> value = 1234;
                syncForThread.notify( value );
            } );

        // syncForThread will be destroyed here
    } // end of scope, syncForThread destroyed

    // waiting on syncForWait must still receive the notification
    auto res = syncForWait.wait( 2s );
    worker.join();

    ASSERT_TRUE( res.has_value() );
    EXPECT_EQ( res.value(), 1234 );
}

} // namespace Multithread

} // namespace Utils
