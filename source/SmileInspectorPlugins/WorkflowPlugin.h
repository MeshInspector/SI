#pragma once
#include "exports.h"

#include "MRViewer/MRRibbonMenuItem.h"

class WorkflowPlugin : public MR::RibbonMenuItem
{
public:
    WorkflowPlugin();
    virtual ~WorkflowPlugin();

    SMILEINSPECTORPLUGINS_API static WorkflowPlugin* instance();

    SMILEINSPECTORPLUGINS_API virtual bool action() override;
    SMILEINSPECTORPLUGINS_API virtual std::string isAvailable(
        const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    SMILEINSPECTORPLUGINS_API virtual bool blocking() const override;
    SMILEINSPECTORPLUGINS_API virtual std::string getDynamicTooltip() const override;
private:
    mutable std::string dynamicTooltip_;
};
