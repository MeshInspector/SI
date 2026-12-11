#pragma once
#include "MRViewer/MRStatePlugin.h"

class MLPrepareSegmentationPlugin : public MR::StateBasePlugin
{
public:
    MLPrepareSegmentationPlugin();
    virtual ~MLPrepareSegmentationPlugin() noexcept;
private:
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual void drawDialog( ImGuiContext* ) override;
    virtual bool onEnable_() override;
    virtual bool onDisable_() override;

    int resolutionIndex_ = 0;
    int closeHops_ = 3;

    bool augment_ = true;
    int phiCount_ = 3;
    int phiStepDeg_ = 5;
    int thetaSteps_ = 6;

    std::filesystem::path outputFolder_;
};
