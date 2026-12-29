#pragma once
#include "exports.h"

#include "DataModelUtils/Workflow/WorkflowState.h"

#include "MRPch/MRTBB.h"
#include "MRViewer/MRRibbonMenuItem.h"

class SmileBasePlugin;

class FastForwardPlugin : public MR::RibbonMenuItem
{
public:
    FastForwardPlugin();
    virtual ~FastForwardPlugin() noexcept;

    SMILEINSPECTORPLUGINS_API static FastForwardPlugin* instance();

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
};

// Whether an automatic run is going on at all - there may be no plugin to ask. Dialogs ask it to tell a
// run apart from a person: a check a person must answer is one a run has nobody to answer with
SMILEINSPECTORPLUGINS_API bool isFastForwardInProgress();

// Adds Auto Prep tab to Clinical settings and applies steps user switched there before. Called once at start, not
// for console run: that one goes by configuration alone
SMILEINSPECTORPLUGINS_API void addAutoPrepSettings();
