#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

class TeethBBoxPlugin : public SmileBasePlugin
{
public:
    TeethBBoxPlugin() : SmileBasePlugin( "TeethBBoxPlugin" ) {}

    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool blocking() const override { return false; }
private:
    void updateBBoxForFdi_( const ToothID fdi );

    virtual void drawDialog( ImGuiContext* ) override {}
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    const MR::Color noIntersectionColor_ = MR::Color::green();
    const MR::Color intersectionColor_ = MR::Color::red();

    std::shared_ptr<MR::Object> bboxParentUpper_;
    std::shared_ptr<MR::Object> bboxParentLower_;
    DentalContainer<std::shared_ptr<MR::Box3f>> bboxes_;
    DentalContainer<std::shared_ptr<MR::ObjectMesh>> bboxMeshes_;
    std::vector<boost::signals2::connection> teethXfConnections_;
};
