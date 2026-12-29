#pragma once

#include "exports.h"

#ifdef _WIN32

#include <tbb/task_group.h>

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>

namespace ScreenRecorder
{

// Runs posted jobs one after another, in the order posted, on a tbb task group
class SerialWorker
{
public:
    void post( std::function<void()> job );
    // Waits until every posted job has run; the calling thread may run them itself
    void wait() { taskGroup_.wait(); }
    int pendingJobs() const { return pendingJobs_.load(); }
private:
    void drain_();

    tbb::task_group taskGroup_;
    std::mutex jobsMutex_;
    std::deque<std::function<void()>> jobs_;
    bool draining_ = false;
    std::atomic_int pendingJobs_ = 0;
};

} // namespace ScreenRecorder

#endif
