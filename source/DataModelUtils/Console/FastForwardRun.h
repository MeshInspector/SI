#pragma once
#include "../exports.h"

// Desktop only: wasm runs steps from their dialogs alone
#ifndef __EMSCRIPTEN__

#include "DataModelUtils/Workflow/WorkflowState.h"

#include "Utils/TaskLoopTimer.h"

#include "MRMesh/MRExpected.h"

namespace DataModel
{
class JawPair;
}

namespace ConsoleTask
{

/// @p requested step, given by argument @p argumentName, has automatic part, so run can do it; needs no case
DATAMODELUTILS_API MR::Expected<void> checkTargetIsAutomatic(
    const std::optional<WorkflowType> requested, const std::string_view argumentName = "stop_after" );

/// Step a run of @p jawPair ends with: @p requested if on path, listed and permitted, else last listed that runs alone
DATAMODELUTILS_API MR::Expected<WorkflowType> resolveFastForwardTarget(
    const std::optional<WorkflowType> requested, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const std::string_view argumentName = "stop_after" );

/// Listed steps on path of @p jawPair up to @p stopAfter not done yet, permitted or not
DATAMODELUTILS_API std::vector<WorkflowType> fastForwardStepsAhead(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const WorkflowType stopAfter );

/// Whether @p workflowType asks AI of cloud service, which bills case of CMS
DATAMODELUTILS_API bool asksCloudAi( const WorkflowType workflowType );

/// Steps of active setup without dialogs after their libraries came; main thread, one run, outlives its `onDone`
class FastForwardRun
{
public:
    /// Steps start once @p beforeSteps calls its `next`; at once without it
    using BeforeSteps = std::function<void( std::function<void()> next )>;

    DATAMODELUTILS_API explicit FastForwardRun( BeforeSteps beforeSteps = {} );

    /// Steps up to and including @p stopAfter, billed as dialogs bill AI of case from CMS; `onDone` on main thread
    DATAMODELUTILS_API void start( WorkflowType stopAfter, std::function<void( MR::Expected<void> )> onDone );

    /// Step last run goes up to
    WorkflowType stopAfter() const { return stopAfter_; }

    /// Run ends as canceled before its next step; any thread
    void requestStop() { stopRequested_ = true; }
private:
    void waitForLibraries_();
    void askToStartSteps_();
    void startSteps_();
    void deliver_( MR::Expected<void> result );

    BeforeSteps beforeSteps_;
    WorkflowType stopAfter_ = WorkflowType::MatchTeeth;
    std::function<void( MR::Expected<void> )> onDone_;
    bool stepsAsked_ = false;
    std::atomic<bool> stopRequested_ = false;
    std::chrono::steady_clock::time_point librariesWaitStart_;
    std::atomic<bool> librariesCheckPosted_ = false;
    // last: stopped before members its callback reaches go
    Utils::Platform::TaskLoopTimer librariesPoll_;
};

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
