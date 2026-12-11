#pragma once

#include "SmileBasePlugin.h"

class CirclePlaneGraphics;

class MidPlanePlugin final : public SmileListenerNoBlockingPlugin<>
{
public:
    MidPlanePlugin();
    virtual ~MidPlanePlugin();
    COREPLUGINS_API static MidPlanePlugin* instance();
private:
    std::shared_ptr<CirclePlaneGraphics> midPlaneGfx_;
    std::shared_ptr<MR::ObjectMesh> occlusalArrowGfx_;
    std::shared_ptr<MR::ObjectMesh> facialArrowGfx_;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual std::string disableReason_() const override;

    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}

    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}
};
