#pragma once
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "Geometry/Nightguard/NightguardGenerator.h"

class IPointInterpolationWidget;
class OcclusalMidPlaneGraphics;

namespace DataModel
{
class Nightguard;
}

class NightguardsGeneratorPlugin : public SmileBasePlugin
{
public:
    NightguardsGeneratorPlugin();
    virtual ~NightguardsGeneratorPlugin();
    static NightguardsGeneratorPlugin* instance();
private:
    virtual IWorkflowState::Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void visibilityOnEnable_() override;
    bool run_( bool clear = true );
    void reset_();
    std::vector<MR::MeshTriPoint> initUpdateDraft_( std::shared_ptr<DataModel::JawScan> jawScan );

    void rebuildTrimLine_( JawType jawType );
    void updateCreateDraftObject_( std::shared_ptr<MR::Mesh> mesh, JawType jawType );
    void updateCreateNightguardObject_( std::shared_ptr<MR::Mesh> mesh, JawType jawType );
    void generateNightguards_();
    void syncContour_( JawType jawType );
    MR::AffineXf3f biteWorldXf_( const DataModel::JawScan& jawScan ) const;
    bool jawOptionsAvailable_() const;
    bool isJawSelected_( JawType jawType ) const;
    void updateDraftsVisibility_();
    void updateShifts_();
    Geometry::Nightguard::GeneratorInput collectInput_( std::shared_ptr<DataModel::JawScan> jawScan );

    std::unordered_map<JawType, std::shared_ptr<IPointInterpolationWidget>> contourWidget_;
    std::unordered_map<JawType, std::shared_ptr<DataModel::Nightguard>> nightguardsMap_;
    std::unordered_map<JawType, std::shared_ptr<MR::ObjectMesh>> draftsMap_;
    float thickness_ = 1.f;
    int range_ = 8; // All teeth
    MR::AffineXf3f upperInitialXf_;
    bool bothJaw_ = false;
    bool usePlane_ = true;
    bool antagonistImprints_ = false;
    Geometry::Nightguard::ImprintsMethod imprintsMethod_ = Geometry::Nightguard::ImprintsMethod::PressInAdvanced;
    float imprintsDistance_ = .3f;
    float imprintsDepth_ = .2f;
    bool generateUpper_ = true;
    bool generateLower_ = true;
    bool addSupport_ = true;
    bool draftVisibility_ = true;
    float jawLiftUp_ = 0;
    float planeLiftUp_ = 0;
    MR::Vector3f lowerJawOrigin_;

    std::shared_ptr<OcclusalMidPlaneGraphics> planesGfx_;
    void setupPlanesGfx_();
    Geometry::Nightguard::GeneratorSettings getGeneratorSettingsAdjustedByUI() const;
    void readSettingsFromSettings_();
    void estimatePlane_();
};
