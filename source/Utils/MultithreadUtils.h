#pragma once

#include "MRMesh/MRExpected.h"

#include <mutex>
#include <optional>
#include <thread>

namespace Utils
{

namespace Multithread
{

template <class T>
class SyncPoint
{
    struct State
    {
        std::mutex mutex;
        std::condition_variable cv;
        MR::Expected<T> result;
        bool signaled = false;
    };
public:
    SyncPoint() : state_( std::make_shared<State>() ) {}

    SyncPoint( const SyncPoint& ) = default;
    SyncPoint& operator=( const SyncPoint& ) = default;

    SyncPoint( SyncPoint&& ) noexcept = default;
    SyncPoint& operator=( SyncPoint&& ) noexcept = default;

    MR::Expected<T> wait( const std::chrono::milliseconds& dur ) const
    {
        auto state = state_;
        std::unique_lock<std::mutex> lock( state->mutex );
        if ( state->cv.wait_for( lock, dur, [&] { return state->signaled; } ) )
        {
            return state->result;
        }
        return MR::unexpected(
            "Timeout while waiting for SyncPoint result; durationMs: " + std::to_string( dur.count() ) );
    }

    void notify( const MR::Expected<T>& result ) const
    {
        auto state = state_;
        {
            std::lock_guard<std::mutex> lock( state->mutex );
            state->result = result;
            state->signaled = true;
        }
        state->cv.notify_all();
    }

    void reset() const
    {
        auto state = state_;
        std::lock_guard<std::mutex> lock( state->mutex );
        state->result = MR::Expected<T>{};
        state->signaled = false;
    }
private:
    std::shared_ptr<State> state_;
};

} // namespace Multithread

} // namespace Utils
