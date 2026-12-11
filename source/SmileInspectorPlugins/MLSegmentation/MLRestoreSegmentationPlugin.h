#pragma once
#include "MRViewer/MRStatePlugin.h"

class MLRestoreSegmentationPlugin : public MR::StateBasePlugin
{
public:
    MLRestoreSegmentationPlugin();
    virtual ~MLRestoreSegmentationPlugin() noexcept;
private:
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual void drawDialog( ImGuiContext* ) override;
    virtual bool onEnable_() override;
    virtual bool onDisable_() override;
};
