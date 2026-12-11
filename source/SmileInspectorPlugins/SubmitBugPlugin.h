#pragma once
#ifdef _WIN32

#include "SubmitBug.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "JiraAPI/SubmitJiraBug.h"

#include "MRMesh/MRObjectMesh.h"

class SubmitBugPlugin : public SmileBasePlugin
{
public:
    SubmitBugPlugin();
    ~SubmitBugPlugin();
private:
    virtual std::string disableReason_() const override { return {}; };

    virtual bool onSmilePluginEnable_() override { return onEnable(); };
    virtual bool onSmilePluginDisable_() override { return onDisable(); };
    virtual void visibilityOnEnable_() override {};
    virtual void visibilityOnDisable_() override {};
    virtual void viewportOnEnable_() override {};
    virtual void viewportOnDisable_() override {};

    virtual void drawDialog( ImGuiContext* ) override;
    bool onEnable();
    bool onDisable();
    virtual bool blocking() const override { return false; }
    void drawSubmitBugContent_( const float buttonHeight );
    std::string responseLabelText_, description_, summary_;
    SubmitJiraBug::JiraIssueResult issue_;
    bool attachSceneObjects_ = false;
    bool canSaveCase_ = false;
};

#endif // _WIN32
