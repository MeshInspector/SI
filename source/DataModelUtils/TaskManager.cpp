#include "TaskManager.h"

#include "Threading.h"

#include "Utils/FatalErrors.h"

namespace
{

// Workers, each running a task that waits or starting ones that do not. The single threaded build has one loop, which
// starts the asynchronous tasks one per tick: TaskLoop::start does nothing while it runs
int sGetLimitCountWorkers()
{
    // at least one: a configuration that says 0 would start no download ever, the splash waiting for them for good
    return Threading::isSingleThread()
        ? 1
        : std::max( 1, MLHelpers::getConfig<int, "technical.TaskManager.MaxCountThreads">() );
}

// Tasks in work at once: a worker runs one that waits, or keeps several that do not, each till its answer
int sGetLimitCountParallelTasks()
{
    return sGetLimitCountWorkers() *
        std::max( 1, MLHelpers::getConfig<int, "technical.TaskManager.MaxAsyncCallsPerThread">() );
}

} // namespace

TaskManager& TaskManager::instance()
{
    static TaskManager manager;
    return manager;
}

void TaskManager::setMainThread( const Threading::MainThread& mainThread )
{
    mainThread_ = mainThread;
}

void TaskManager::ITask::stop()
{
    stopSignal_ = true;
}

bool TaskManager::ITask::isCanceled() const
{
    return stopSignal_ || Threading::stopRequested();
}

void TaskManager::ITask::runAsync( OnRun /*onDone*/ )
{
    MLHelpers::fatalError( fmt::format( "Task '{}' runs asynchronously, but has no runAsync of its own", name ) );
}

int TaskManager::addTask( std::shared_ptr<ITask> task )
{
    const auto ids = addTasks( { std::move( task ) } );
    return ids[0];
}

std::vector<int> TaskManager::addTasks( std::vector<std::shared_ptr<ITask>> tasks )
{
    std::vector<int> taskIds;
    if ( tasks.empty() )
        return taskIds;

    std::reverse( tasks.begin(), tasks.end() );

    std::unique_lock guard( mutex_ );

    std::vector<Task> tasksWithInfo;
    for ( int index = (int)( tasks.size() ) - 1; index >= 0; --index )
    {
        Task task;
        task.task = std::move( tasks[index] );

        if ( !task.task->taskId )
            task.task->taskId = ++nextTaskId_;
        task.info.id = task.task->taskId.value();
        task.info.state = TaskState::Pending;
        task.info.name = task.task->name.empty() ? fmt::format( "Task {}", task.info.id ) : task.task->name;
        tasksWithInfo.push_back( task );

        taskIds.push_back( task.info.id );
    }

    // sort tasks by priority
    tasksWithInfo.insert( tasksWithInfo.end(), pendingTasks_.begin(), pendingTasks_.end() );
    std::stable_sort(
        tasksWithInfo.begin(), tasksWithInfo.end(),
        []( const auto& first, const auto& second ) { return first.task->priority < second.task->priority; } );
    pendingTasks_ = std::move( tasksWithInfo );

    Logs::info( "TaskManager: count of tasks for running is {}", pendingTasks_.size() );

    startWorkers_();
    return taskIds;
}

void TaskManager::startWorkers_()
{
    const int freeTasks = sGetLimitCountParallelTasks() - int( runningTasks_.size() );
    const int freeWorkers = sGetLimitCountWorkers() - countTaskRunning_;
    const int allowedToAdd = std::min( { int( pendingTasks_.size() ), freeTasks, freeWorkers } );
    for ( int i = 0; i < allowedToAdd; ++i )
    {
        worker_.start(
            [this]()
            {
                if ( runTask_() )
                    return true; // next task exists => continue task
                return false; // stop task
            },
            Threading::isSingleThread() ? 100 : 0 );
        ++countTaskRunning_;
        Logs::info( "TaskManager: run worker thread, count of workers is {}", countTaskRunning_ );
    }
}

std::vector<TaskManager::TaskInfo> TaskManager::getTasksInfo()
{
    std::vector<TaskManager::TaskInfo> info;
    std::shared_lock guard( mutex_ );
    for ( auto& task : pendingTasks_ )
    {
        info.push_back( task.info );
    }
    for ( int index = (int)( runningTasks_.size() ) - 1; index >= 0; --index )
    {
        info.push_back( runningTasks_[index].info );
    }
    for ( int index = (int)( finishedTasks_.size() ) - 1; index >= 0; --index )
    {
        info.push_back( finishedTasks_[index].info );
    }
    return info;
}

std::optional<TaskManager::TaskState> TaskManager::getTaskState( const std::string& name )
{
    for ( const auto& taskInfo : getTasksInfo() )
    {
        if ( taskInfo.name == name )
            return taskInfo.state;
    }
    return {};
}

std::optional<TaskManager::TaskState> TaskManager::getTaskState( const int taskId )
{
    for ( const auto& taskInfo : getTasksInfo() )
    {
        if ( taskInfo.id == taskId )
            return taskInfo.state;
    }
    return {};
}

void TaskManager::stopTask( const int taskId )
{
    std::unique_lock lock( mutex_ );
    const auto it = std::find_if(
        runningTasks_.begin(), runningTasks_.end(), [taskId]( const Task& t ) { return t.info.id == taskId; } );
    if ( it != runningTasks_.end() )
    {
        it->task->stop();
        it->info.state = TaskState::Canceling;
    }
}

void TaskManager::restartTask( const int taskId )
{
    std::shared_ptr<ITask> task;
    {
        std::unique_lock lock( mutex_ );
        const auto it = std::find_if(
            finishedTasks_.begin(), finishedTasks_.end(), [taskId]( const Task& t ) { return t.info.id == taskId; } );
        if ( it != finishedTasks_.end() )
        {
            if ( it->task )
            {
                task = it->task;
                finishedTasks_.erase( it );
            }
        }
    }
    if ( task )
    {
        task->reset();
        addTask( std::move( task ) );
    }
}

bool TaskManager::isRestartTaskAvailable( const int taskId )
{
    std::unique_lock lock( mutex_ );
    if ( blockedForRun_.contains( taskId ) )
        return false;
    const auto it = std::find_if(
        finishedTasks_.begin(), finishedTasks_.end(), [taskId]( const Task& t ) { return t.info.id == taskId; } );
    if ( it != finishedTasks_.end() && it->task && it->task->restartable() )
        return true;

    return false;
}

void TaskManager::blockRunTask( const int taskId )
{
    std::unique_lock lock( mutex_ );
    blockedForRun_.insert( taskId );

    // remove task from pending tasks
    {
        const auto it = std::find_if(
            pendingTasks_.begin(), pendingTasks_.end(), [taskId]( const Task& t ) { return t.info.id == taskId; } );
        if ( it != pendingTasks_.end() )
        {
            pendingTasks_.erase( it );
            return;
        }
    }
    // clear task data if task finished
    {
        const auto it = std::find_if(
            finishedTasks_.begin(), finishedTasks_.end(), [taskId]( const Task& t ) { return t.info.id == taskId; } );
        if ( it != finishedTasks_.end() )
        {
            it->task = {};
            return;
        }
    }
}

void TaskManager::stop()
{
    stopSignal_ = true;
    {
        std::unique_lock lock( mutex_ );
        for ( auto& task : runningTasks_ )
        {
            task.task->stop();
            task.info.state = TaskState::Canceling;
        }
    }
    worker_.stop();
    pendingTasks_ = {};
}

void TaskManager::run_()
{
    while ( runTask_() )
    {
    }
}

bool TaskManager::runTask_()
{
    Task task;
    {
        std::unique_lock lock( mutex_ );
        // full only while asynchronous tasks wait for their answer: the end of one starts the worker again
        const bool full = int( runningTasks_.size() ) >= sGetLimitCountParallelTasks();
        if ( stopSignal_ || pendingTasks_.empty() || full )
        {
            --countTaskRunning_;
            Logs::info( "TaskManager: exit from worker thread, count of workers is {}", countTaskRunning_ );
            return false;
        }
        task = std::move( pendingTasks_[pendingTasks_.size() - 1] );
        task.info.state = TaskState::Running;
        pendingTasks_.pop_back();
        runningTasks_.push_back( task );
        Logs::info(
            "TaskManager: run task {}, count of pending tasks {}, count of running tasks {}", task.info.name,
            pendingTasks_.size(), runningTasks_.size() );
    }

    // holds its place till its callback, while the worker may go on to the next one
    if ( task.task->runsAsync() )
    {
        task.task->runAsync(
            [this, task]( MR::Expected<std::shared_ptr<ITaskResult>> res )
            {
                auto finish = [this, task, res = std::move( res )]() mutable
                {
                    // an answer that comes as the application ends is handed to nobody, as runInBackground does
                    if ( Threading::stopRequested() )
                        return;
                    finishTask_( task, std::move( res ) );
                    std::unique_lock lock( mutex_ );
                    if ( !stopSignal_ )
                        startWorkers_();
                };
                // the answer comes on the main thread, and what follows it - the task's onFinished, a library hashed
                // whole - is work of the processor: a worker does it where there is one, as it did a task that waited
                if ( Threading::isSingleThread() )
                    finish();
                else
                    Threading::runInBackgroundImpl( mainThread_, std::move( finish ) );
            } );
        return true;
    }
    auto res = task.task->run();
    finishTask_( std::move( task ), std::move( res ) );
    return true;
}

void TaskManager::finishTask_( Task task, MR::Expected<std::shared_ptr<ITaskResult>> res )
{
    {
        std::unique_lock lock( mutex_ );
        runningTasks_.erase(
            std::remove_if(
                runningTasks_.begin(), runningTasks_.end(),
                [id = task.info.id]( const Task& t ) { return t.info.id == id; } ),
            runningTasks_.end() );

        if ( task.task->isCanceled() )
            task.info.state = TaskState::Canceled;
        else
            task.info.state = res ? TaskState::Finished : TaskState::Failed;

        if ( task.info.state != TaskState::Failed || task.task->countAttemptsAfterFail == 0 )
        {
            finishedTasks_.push_back( task );
            // remove task data if task successfully finished => no need restart
            if ( task.info.state == TaskState::Finished )
            {
                blockedForRun_.insert( task.info.id );
                finishedTasks_[finishedTasks_.size() - 1].task = {};
            }
            // a task ends in a worker or, single threaded, in a tick of the loop of tasks - neither draws, so an empty
            // command wakes the viewer to show the list. Only an asynchronous one of the single threaded build ends in
            // the frame of its answer; the multithreaded build hands that end to a worker after the frame
            if ( !task.task->runsAsync() || !Threading::isSingleThread() )
                mainThread_.post( []() {} );
        }
    }

    if ( task.info.state == TaskState::Finished )
    {
        Logs::info( "TaskManager: task '{}' has been finished successfully!", task.info.name );

        if ( task.task->onFinished )
            task.task->onFinished( std::move( res.value() ) );
    }
    else if ( task.info.state == TaskState::Failed )
    {
        Logs::error( "TaskManager: task '{}' has been finished with error: {}", task.info.name, res.error() );

        if ( task.task->onError )
            task.task->onError( res.error() );

        // an asynchronous task may end after stop(): a stopped manager starts nothing again
        if ( stopSignal_ )
            return;
        --task.task->countAttemptsAfterFail;
        if ( task.task->countAttemptsAfterFail >= 0 )
        {
            // try download file again
            mainThread_.post( [this, repeatTask = task.task]() { addTask( repeatTask ); } );
        }
        else if ( task.task->onErrorAfterAllAttempts )
        {
            // all attemps failed
            task.task->onErrorAfterAllAttempts( res.error() );
        }
    }
    else
    {
        Logs::warn( "TaskManager: task '{}' was cancelled", task.info.name );
    }
}
