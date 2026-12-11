#pragma once
#include "../exports.h"

#include "../MainThread.h"

#include "MRMesh/MRExpected.h"

#include <functional>

enum class WorkflowType
{
    None,
    OcclusalFacialSetup,
    Articulation,
    Segmentation,
    MatchTeeth,
    RealGingiva,
    FinalPos,
    Staging,
    Export,
    VeneerTrimLine,
    VeneerGenerator,
    VeneerExport,
    NightguardsGenerator,
    NightguardsExport,
    // A tool rather than a step: deliberately absent from getWorkflowPath().
    Attachments
};

namespace Workflow
{

// How a step works with no dialog, unattended
struct HeadlessRun
{
    // Where scene change runs, later, while network work goes to the background; the application gives
    // MainThread::viewer(). Left in place, whole work runs at once on caller's thread - for tests and callers
    // without event loop
    Threading::MainThread mainThread;
    // whether case is billed for AI it asks, as dialog bills it
    bool chargeMeteredAction = false;
};

// Interface for checking plugin's workflow state to determine plugin have had work to do or no
class IWorkflowState
{
public:
    struct Work
    {
        // true if plugin has work by workflow
        bool hasWork = false;
        // work callback inside plugin
        std::function<void()> callback = {};
        // by default if current plugin has no work after callback finished we should go to next workflow plugin
        // immediately, if stayInPluginAfterWorkFinished is true we will stay in plugin even if plugin has no work
        bool stayInPluginAfterWorkFinished = false;
        std::string callbackDefinition;
        std::string workDefinition;
        operator bool() const { return hasWork; }
    };

    virtual ~IWorkflowState() = default;
    // return false if no work for plugin and true if has work to do and callback for next step if exists.
    // The pair to answer about is the walk's to choose, so a step never asks which one is active
    virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) = 0;
    // return true if the step can be worked on right now - its data is in place and the user is allowed
    virtual bool isAvailable() const = 0;
    // the step a walk over the path is at, for the log and for what a tooltip says
    virtual const std::string& stepName() const = 0;
    // which step of the path this is; None for what is no step of the workflow
    virtual WorkflowType getWorkflowType() const = 0;
    // return true while plugin do something after callback (not in gui thread)
    virtual bool isInProgress() const { return false; }
    // return true after plugin work was canceled
    virtual bool isCanceled() const { return false; }
    // Why the automatic part of the step gave up, empty while all is well. A run reads it once the step
    // has finished and stops there instead of asking the same step again
    virtual std::string failReason() const { return {}; }

    // Whether step does its work with no dialog, through runHeadless; a plugin step does not
    virtual bool runsHeadless() const { return false; }
    // Does one piece of work of step with no dialog: network off main thread, scene on it through
    // run.mainThread. @p onDone runs once, on main thread, with error or cancel if any
    virtual void runHeadless(
        const std::shared_ptr<DataModel::JawPair>& /*jawPair*/, const HeadlessRun& /*run*/,
        std::function<void( MR::Expected<void> )> onDone )
    {
        onDone( MR::unexpected( std::string( "step does not run headless" ) ) );
    }
};

class WorkflowStateWithProgress : public IWorkflowState
{
public:
    using ProgressHolder = std::shared_ptr<int>;

    WorkflowStateWithProgress( const WorkflowType workflowType ) : workflowType_( workflowType ) {}
    virtual ~WorkflowStateWithProgress() = default;

    virtual bool isInProgress() const override { return progressHoldersCount_.load() > 0; }
    virtual bool isCanceled() const override { return isCanceled_.load(); }
    DATAMODELUTILS_API virtual std::string failReason() const override;
    virtual WorkflowType getWorkflowType() const override { return workflowType_; }

    // Why this user may not set the automatic part of the step going - what the button that starts it
    // says. See Workflow::checkStepPermission.
    DATAMODELUTILS_API std::string permissionDisabledReason() const;

    // Why an automatic run passes this step by, asked by the step about itself - the case type is all it
    // lacks to answer. Empty when a run takes it on. See Workflow::checkFastForwardEnabled.
    DATAMODELUTILS_API std::string fastForwardDisabledReason( const Utils::CaseType caseType ) const;
protected:
    ProgressHolder startProgressHolding_()
    {
        enableProgress_();
        progressHoldersCount_++;
        return std::shared_ptr<int>(
            new int( 0 ),
            [this]( int* ptr )
            {
                delete ptr;
                progressHoldersCount_--;
            } );
    }
    DATAMODELUTILS_API void enableProgress_();
    void cancelProgress_() { isCanceled_.store( true ); }
    // The automatic part of the step gave up: a run stops here and says why. Cleared by the next attempt
    DATAMODELUTILS_API void failProgress_( const std::string& reason );
    const WorkflowType workflowType_;
private:
    std::atomic_int progressHoldersCount_ = 0;
    std::atomic_bool isCanceled_ = false;
    mutable std::shared_mutex failMutex_;
    std::string failReason_;
};

// The steps known to the application, by the workflow type each one carries. Whoever implements a step
// registers it once at startup, and a walk over the path finds it here rather than through the plugins.
DATAMODELUTILS_API void registerStep( IWorkflowState* const step );
DATAMODELUTILS_API IWorkflowState* getStep( const WorkflowType workflowType );

// The steps that are no plugin of their own, made and registered here so that the set is seen in one place
// and an application without the plugins gets the same one. Called once at startup
DATAMODELUTILS_API void registerDefaultSteps();

// By value: RealGingiva belongs to the path only where technical.Gingiva.AllowRealGingiva is on
DATAMODELUTILS_API std::vector<WorkflowType> getWorkflowPath(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair );

// The first step of the path with work to do, whoever is to do it, and the first one a run may take on
// its own - which is not the same step: a run walks past what it may not run rather than stopping there
DATAMODELUTILS_API IWorkflowState* findFirstStepReadyToWork(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair );
DATAMODELUTILS_API IWorkflowState* findFirstStepForFastForward(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair );

// Walks path of @p jawPair in order of fast forward, step after step through runHeadless, up to and including
// @p stopAfter. A step that runs no headless - a plugin - ends walk in @p onPluginStep, its owner going on from
// there; otherwise @p onDone, with error of a step if any. Both on main thread
DATAMODELUTILS_API void runSteps(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const WorkflowType stopAfter, const HeadlessRun& run,
    std::function<void( IWorkflowState* )> onPluginStep, std::function<void( MR::Expected<void> )> onDone );
// Whether a run that stops after `stopAfter` comes to `workflowType` only later, in order of
// technical.Workflow.FastForward.Enabled; a step of path the list lacks stands right after the listed steps path puts
// before it. False if either is neither listed nor on path
DATAMODELUTILS_API bool isStepPast(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const WorkflowType workflowType, const WorkflowType stopAfter );
// Whether a run may take @p workflowType: step of @p path, or Attachments - tool, not step of path, which run takes
// only where product lists it
[[nodiscard]] DATAMODELUTILS_API bool canBeInRun(
    const std::vector<WorkflowType>& path, const WorkflowType workflowType );
// Where a run ends: the last step the product lists for it that the path holds, or Attachments; None if none is
DATAMODELUTILS_API WorkflowType
getFastForwardLanding( const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair );
// Where a run with no dialog ends: the last listed step of the path a run takes on its own - automatic and
// permitted; None if none is. Landing may be past it, a step of the user's
DATAMODELUTILS_API WorkflowType
getFastForwardLastAutomaticStep( const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair );
DATAMODELUTILS_API WorkflowType getNextStep(
    const Utils::CaseType caseType, const WorkflowType workflowType,
    const std::shared_ptr<DataModel::JawPair>& jawPair );

} // namespace Workflow
