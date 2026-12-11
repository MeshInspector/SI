#pragma once

#include "SmileBasePlugin.h"

// The switch of the bite jump: active while the jump is shown, in AfterFinal standing on its stage. It has
// no dialog of its own - computing and tuning the jump is BiteJumpSetupPlugin, whose button the analysis
// panel draws beside this one
class VirtualBitePlugin : public SmileListenerNoBlockingPlugin<>
{
public:
    VirtualBitePlugin();
    virtual ~VirtualBitePlugin();

    COREPLUGINS_API static VirtualBitePlugin* instance();
private:
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;

    virtual std::string disableReason_() const override;
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}

    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}

    boost::signals2::scoped_connection dataConnectionPersistent_;
};
