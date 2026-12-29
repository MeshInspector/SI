#ifdef _WIN32

#include "SerialWorker.h"

#include <objbase.h>

namespace ScreenRecorder
{

void SerialWorker::post( std::function<void()> job )
{
    std::scoped_lock lock( jobsMutex_ );
    jobs_.push_back( std::move( job ) );
    ++pendingJobs_;
    if ( !draining_ )
    {
        draining_ = true;
        taskGroup_.run( [this] { drain_(); } );
    }
}

void SerialWorker::drain_()
{
    // wait() may run jobs on the main thread, maybe an STA already: Media Foundation objects work from either
    const bool comInitialized = SUCCEEDED( CoInitializeEx( nullptr, COINIT_MULTITHREADED ) );
    bool jobsLeft = true;
    while ( jobsLeft )
    {
        std::function<void()> job;
        {
            std::scoped_lock lock( jobsMutex_ );
            jobsLeft = !jobs_.empty();
            if ( jobsLeft )
            {
                job = std::move( jobs_.front() );
                jobs_.pop_front();
            }
            else
                draining_ = false;
        }
        if ( job )
        {
            job();
            --pendingJobs_;
        }
    }
    if ( comInitialized )
        CoUninitialize();
}

} // namespace ScreenRecorder

#endif
