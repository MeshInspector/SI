#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

struct CollisionSimulator;

class CollisionSimulatorTestPlugin : public SmileBasePlugin
{
public:
    CollisionSimulatorTestPlugin();
    virtual ~CollisionSimulatorTestPlugin();
    static CollisionSimulatorTestPlugin* instance();

    virtual void drawDialogContent_( ImGuiContext* ) override;
private:
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}
    std::shared_ptr<CollisionSimulator> collisionSimulator_;
    std::shared_ptr<DataModel::JawScan> jawScan_;

    std::pair<MR::Vector3f, MR::Vector3f> getForceByIndex( int idx, float k = 1.f );
    void moveIt_();
    bool runForceAnimation_ = false;
    bool runInertionAnimation_ = false;
    float speed_ = 0.f;
};
