#pragma once

#include "TaskManager.h"
#include "MainThread.h"

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

// A task of TaskManager that keeps its outcome for whoever asks after it was queued - whenDone where nothing may wait,
// wait on a worker - and hands on the progress of its work
template <typename T>
class TaskWithOutcome : public TaskManager::ITask
{
public:
    using Outcome = MR::Expected<T>;
    using OnOutcome = std::function<void( const Outcome& outcome )>;

    // run again, it would bring an outcome nobody waits for any more
    virtual bool restartable() const override { return false; }

    // @p onDone gets the outcome once: at once when the task has ended, otherwise on the thread that ends it - the main
    // one in wasm
    void whenDone( OnOutcome onDone )
    {
        std::unique_lock lock( mutex_ );
        if ( !outcome_ )
        {
            waiting_.push_back( std::move( onDone ) );
            return;
        }
        const auto outcome = *outcome_;
        lock.unlock();
        onDone( outcome );
    }

    // A worker: the same, waited for. The application ending drops the tasks not started, which would never end, and a
    // Cancel of the progress counts while the task still waits in the queue and reports nothing: canceled then
    Outcome wait()
    {
        std::unique_lock lock( mutex_ );
        while ( !doneCondition_.wait_for(
            lock, std::chrono::milliseconds( 100 ), [this]() { return outcome_.has_value(); } ) )
        {
            const auto listener = listener_;
            const float progress = lastProgress_;
            lock.unlock();
            const bool canceled = Threading::stopRequested() || ( listener && !listener( progress ) );
            if ( canceled )
            {
                stop();
                return MR::unexpected( MR::stringOperationCanceled() );
            }
            lock.lock();
        }
        return *outcome_;
    }

    // The outcome when the task has ended, without waiting
    std::optional<Outcome> outcomeIfDone()
    {
        std::unique_lock lock( mutex_ );
        return outcome_;
    }

    // Where the progress goes from now on; it gets the part made so far at once. Empty stops it
    void setProgressCallback( MR::ProgressCallback progressCb )
    {
        std::unique_lock lock( mutex_ );
        listener_ = std::move( progressCb );
        const auto listener = listener_;
        const float progress = lastProgress_;
        lock.unlock();
        if ( listener )
            listener( progress );
    }
protected:
    // The end of the work, kept once and told to those waiting; gives what run returns, or runAsync hands on
    MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> finish_( const Outcome& outcome )
    {
        std::unique_lock lock( mutex_ );
        if ( !outcome_ )
        {
            // a stopped task that came to its end all the same (a fetch is not stopped) keeps nothing: TaskManager
            // holds a canceled task for good, and the file in it
            outcome_ = stopSignal_ && outcome ? Outcome( MR::unexpected( MR::stringOperationCanceled() ) ) : outcome;
            // nothing to report any more; a task TaskManager keeps after a failure would hold whoever showed it
            listener_ = {};
            const auto kept = *outcome_;
            auto waiting = std::exchange( waiting_, {} );
            lock.unlock();
            doneCondition_.notify_all();
            for ( const auto& onDone : waiting )
                onDone( kept );
            if ( !kept )
                return MR::unexpected( kept.error() );
            return std::make_shared<TaskManager::ITaskResult>();
        }
        if ( !outcome )
            return MR::unexpected( outcome.error() );
        return std::make_shared<TaskManager::ITaskResult>();
    }

    // The progress callback the work reports to: false once the task is stopped - also by the listener, whose false is
    // a Cancel of whoever shows the progress
    MR::ProgressCallback progressCallback_()
    {
        return [this]( const float progress )
        {
            std::unique_lock lock( mutex_ );
            lastProgress_ = progress;
            const auto listener = listener_;
            lock.unlock();
            if ( listener && !listener( progress ) )
                stop();
            return !stopSignal_;
        };
    }
private:
    std::mutex mutex_;
    std::condition_variable doneCondition_;
    std::optional<Outcome> outcome_;
    std::vector<OnOutcome> waiting_;
    float lastProgress_ = 0.f;
    MR::ProgressCallback listener_;
};
