#pragma once
#include "exports.h"

#include "SmileBasePlugin.h"

class SceneListWidget : public SmileBasePlugin
{
public:
    SceneListWidget();
    virtual ~SceneListWidget();

    COREPLUGINS_API static SceneListWidget* instance();

    COREPLUGINS_API void initialize();
    COREPLUGINS_API void saveSceneSize( const MR::Vector2i& sceneSize ) { savedSceneSize_ = sceneSize; }
    COREPLUGINS_API const MR::Vector2i& getSavedSceneSize() { return savedSceneSize_; }
private:
    bool onSmilePluginEnable_() override;
    bool onSmilePluginDisable_() override;
    virtual bool blocking() const override { return false; }

    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}

    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    MR::Vector2i savedSceneSize_;
};
