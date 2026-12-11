#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

class AnatomicalBasisShowerPlugin : public SmileBasePlugin
{
public:
    AnatomicalBasisShowerPlugin();
    virtual ~AnatomicalBasisShowerPlugin();

    static AnatomicalBasisShowerPlugin* instance();

    virtual bool blocking() const override { return false; };
    virtual void drawDialog( ImGuiContext* ) override {}
private:
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;

    virtual std::string disableReason_() const override;

    virtual void connectDataOnEnable_() override {}
    virtual void disconnectDataOnDisable_() override {}
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}
};
