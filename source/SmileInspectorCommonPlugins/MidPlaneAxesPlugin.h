#pragma once

#include "SmileBasePlugin.h"

class MidPlaneAxesPlugin final : public SmileListenerNoBlockingPlugin<>
{
public:
    MidPlaneAxesPlugin();
    virtual ~MidPlaneAxesPlugin();
    COREPLUGINS_API static MidPlaneAxesPlugin* instance();
private:
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual std::string disableReason_() const override;

    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}

    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}

    std::shared_ptr<MR::ObjectMesh> occlusalArrowGfx_;
    std::shared_ptr<MR::ObjectMesh> facialArrowGfx_;
};
