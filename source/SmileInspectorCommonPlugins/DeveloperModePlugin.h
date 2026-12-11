#pragma once
#include "exports.h"

#include "SmileBasePlugin.h"

class DeveloperModePlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::KeyDownListener>
{
public:
    COREPLUGINS_API static bool isDeveloperModeEnabled();
private:
    virtual void init( MR::Viewer* _viewer ) override;
    virtual void shutdown() override;
    virtual bool onKeyDown_( int key, int modifier ) override;
};

class DeveloperMenuPlugin : public SmileBasePlugin
{
public:
    COREPLUGINS_API DeveloperMenuPlugin();
    COREPLUGINS_API virtual ~DeveloperMenuPlugin();

    virtual bool blocking() const override { return false; }
private:
    virtual std::string disableReason_() const override;
    virtual void drawDialogContent_( ImGuiContext* ) override;

    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}
};
