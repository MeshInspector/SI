#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "MRMesh/MRMapOrHashMap.h"

class MechanicalArticulator;

class MechanicalArticulatorPlugin : public SmileBasePlugin
{
public:
    MechanicalArticulatorPlugin();
    virtual ~MechanicalArticulatorPlugin();
    static MechanicalArticulatorPlugin* instance();

    virtual void drawDialogContent_( ImGuiContext* ) override;
private:
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void visibilityOnEnable_() override;
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    void reset_();
    void restart_();
    std::shared_ptr<MechanicalArticulator> initArticulator_();
    void setJawScanUpperXf( MR::AffineXf3f );
    std::shared_ptr<MechanicalArticulator> mechanicalArticulator_;
    std::shared_ptr<DataModel::JawScan> jawScanUpper_;
    std::shared_ptr<DataModel::JawScan> jawScanLower_;
    MR::AffineXf3f initialLowerXf_;
    MR::AffineXf3f initialUpperXf_;
    float forceCoeff_ = 10.f;
    bool runAnimation_ = false;
    float speed_ = 0.f;

    int speedLessThenLimitCounter_ = 0;
    int stopCondition_ = 10;
    float speedLimit_ = 0.2f;
    bool showSuccess_ = false;
    std::string performanceStatusStr_;
    std::string statisticsStr_;
    MR::FaceMapOrHashMap tgt2srcFaces_; // upper Jaw
    MR::VertMapOrHashMap tgt2srcVerts_; // lower Jaw
    bool useCrownPart_ = true;
    bool useCollider_ = true;
};
