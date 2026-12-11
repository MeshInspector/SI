#pragma once
#include "exports.h"

#include "DataModelUtils/Workflow/WorkflowState.h"

#include "MRPch/MRTBB.h"
#include "MRViewer/MRRibbonMenuItem.h"

#include <functional>
#include <optional>

class SmileBasePlugin;

// How a run ended: the last step whose work it finished, and why it stopped short if it did
struct FastForwardResult
{
    WorkflowType lastStep = WorkflowType::None; // None if it finished no step
    std::string error; // empty when it went to its end; else what failed, was cancelled or timed out
};

class FastForwardPlugin : public MR::RibbonMenuItem
{
public:
    FastForwardPlugin();
    virtual ~FastForwardPlugin() noexcept;

    SMILEINSPECTORPLUGINS_API static FastForwardPlugin* instance();

    /// Run the next action() only up to and including `stopAfter` (nullopt = full pipeline).
    SMILEINSPECTORPLUGINS_API void setStopAfterWorkflow( const std::optional<WorkflowType> stopAfter );

    /// Whether the next action() run closes the dialog it drove last before it tells of its end. For a caller with no
    /// screen that goes on by steps with no dialog: such a step must not rebuild stages under a dialog still open.
    SMILEINSPECTORPLUGINS_API void setCloseDialogWhenFinished( const bool close );

    /// Callback invoked (on the main thread) once when the next action() run finishes, told how it ended; {} to clear.
    SMILEINSPECTORPLUGINS_API void setOnFinished( std::function<void( const FastForwardResult& )> onFinished );

    virtual bool action() override;
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual bool blocking() const override;
    virtual std::string getDynamicTooltip() const override;
    bool isInProgress() const { return inProgress_.load() || isAvailableCheck_; }
private:
    mutable std::string dynamicTooltip_;
    std::atomic_bool inProgress_ = false;
    mutable bool isAvailableCheck_ = false;
    tbb::task_group thread_;
    std::atomic_bool stopThread_ = false;
    // stopAfterWorkflow_/closeDialogWhenFinished_/onFinished_: set only while no action() is running; read on the
    // worker thread.
    std::optional<WorkflowType> stopAfterWorkflow_;
    bool closeDialogWhenFinished_ = false;
    std::function<void( const FastForwardResult& )> onFinished_;
};

// Whether an automatic run is going on at all - there may be no plugin to ask. Dialogs ask it to tell a
// run apart from a person: a check a person must answer is one a run has nobody to answer with
SMILEINSPECTORPLUGINS_API bool isFastForwardInProgress();
