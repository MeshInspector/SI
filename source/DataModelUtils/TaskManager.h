#pragma once
#include "exports.h"

#include "MainThread.h"

#include "Utils/PlatformDepended.h"

#include "MRMesh/MRExpected.h"

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <shared_mutex>
#include <string>
#include <vector>

class TaskManager
{
public:
    struct ITaskResult
    {
        virtual ~ITaskResult() = default;
    };

    class ITask
    {
    public:
        using CallbackOnFinished = std::function<void( std::shared_ptr<ITaskResult> )>;
        using CallbackOnError = std::function<void( const std::string& )>;
        using OnRun = std::function<void( MR::Expected<std::shared_ptr<ITaskResult>> result )>;

        virtual MR::Expected<std::shared_ptr<ITaskResult>> run() = 0;
        // A task that waits for nobody - a download in wasm, both builds - says so and is started by runAsync instead
        // of run: it returns at once, and @p onDone gets what run would return, on the main thread. Its worker goes on
        // to the next task meanwhile. What follows onDone - onFinished, onError - runs on a worker of the multithreaded
        // build, as for a task that waits, and on the main thread of the single threaded one
        virtual bool runsAsync() const { return false; }
        // false: a failed or canceled one is not offered to be run again
        virtual bool restartable() const { return true; }
        // fatal unless overridden: a task that says runsAsync must not fall back to waiting on the main thread
        DATAMODELUTILS_API virtual void runAsync( OnRun onDone );
        DATAMODELUTILS_API virtual void stop();
        // reset data before re-run
        virtual void reset() { stopSignal_ = false; }
        // stopped, or the application is ending (Threading::requestStop)
        DATAMODELUTILS_API bool isCanceled() const;

        std::string name;
        int priority = 0;
        int countAttemptsAfterFail = 0; // count of attempts if we got error while running

        CallbackOnFinished onFinished;
        CallbackOnError onError;
        CallbackOnError onErrorAfterAllAttempts;
    protected:
        std::atomic<bool> stopSignal_ = false;
    private:
        // task id in TaskManager
        std::optional<int> taskId;
        friend class TaskManager;
    };

    enum class TaskState
    {
        Pending,
        Running,
        Finished,
        Failed,
        Canceling,
        Canceled,
    };

    struct TaskInfo
    {
        int id = -1;
        std::string name;
        TaskState state = TaskState::Pending;
    };
    struct Task
    {
        TaskInfo info;
        std::shared_ptr<ITask> task;
    };

    DATAMODELUTILS_API static TaskManager& instance();
    // Where the end of a task wakes the loop and a failed one is queued again: set once at start, before the first
    // task. Left unset, both happen on the worker that ran it
    DATAMODELUTILS_API void setMainThread( const Threading::MainThread& mainThread );
    DATAMODELUTILS_API void stop();

    // return task id
    DATAMODELUTILS_API int addTask( std::shared_ptr<ITask> task );
    // return task ids
    DATAMODELUTILS_API std::vector<int> addTasks( std::vector<std::shared_ptr<ITask>> tasks );

    DATAMODELUTILS_API std::vector<TaskInfo> getTasksInfo();
    DATAMODELUTILS_API std::optional<TaskState> getTaskState( const int taskId );
    DATAMODELUTILS_API std::optional<TaskState> getTaskState( const std::string& name );

    DATAMODELUTILS_API void stopTask( const int taskId );
    DATAMODELUTILS_API void restartTask( const int taskId );
    DATAMODELUTILS_API bool isRestartTaskAvailable( const int taskId );
    DATAMODELUTILS_API void blockRunTask( const int taskId );
private:
    TaskManager() = default;
    TaskManager( const TaskManager& ) = delete;
    TaskManager& operator=( const TaskManager& ) = delete;
    TaskManager( TaskManager&& ) noexcept = delete;
    TaskManager& operator=( TaskManager&& ) noexcept = delete;

    void run_();
    // Under mutex_: starts workers for the pending tasks, as many as the limits of tasks in work and of workers allow
    void startWorkers_();
    // return true if next task exists
    bool runTask_();
    // What follows the run of a task, synchronous or not: its state, its callbacks, another attempt
    void finishTask_( Task task, MR::Expected<std::shared_ptr<ITaskResult>> res );

    mutable std::shared_mutex mutex_;
    int nextTaskId_ = 0;
    int countTaskRunning_ = 0;
    std::atomic<bool> stopSignal_ = false;
    std::vector<Task> pendingTasks_;
    std::vector<Task> runningTasks_;
    std::vector<Task> finishedTasks_;
    std::set<int> blockedForRun_;
    Threading::MainThread mainThread_;
    Utils::Platform::TaskLoop worker_; // async task
};
