// Follows tooth under compass, in whichever plugin puts teeth under it (Final Position, Match Teeth).
// If a tooth is moved or selected for movement:
// 1) A plane is constructed using its Buccal and Occlusal directions.
// 2) Section(s) of the antagonist teeth (or all teeth in the opposite jaw) are extracted along this plane.
// 3) The resulting section contours are added to the scene as Ancillary objects.
// 4) All previously generated contours are removed.
// On deactivation, all Ancillary objects created by this plugin are deleted.

#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

// This plugin observes teeth transformations and generates cross-sections of antagonists.

class AntagonistTeethSectionPlugin : public SmileListenerPlugin<MR::PreDrawListener>
{
public:
    AntagonistTeethSectionPlugin();
    virtual ~AntagonistTeethSectionPlugin();

    static AntagonistTeethSectionPlugin* instance();
private:
    virtual bool blocking() const override { return false; };
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void preDraw_() override;
    virtual void visibilityOnEnable_() override {};
    virtual void visibilityOnDisable_() override {};
    virtual void viewportOnEnable_() override {};
    virtual void viewportOnDisable_() override {};
    virtual void setCameraOnEnable_() override {};
    virtual void setCameraOnDisable_() override {};

    virtual void drawDialogContent_( ImGuiContext* ) override;

    void onToothTransformStart_( const std::shared_ptr<MR::Object>& obj );
    void onToothTransformEnd_( const std::shared_ptr<MR::Object>& obj );
    void updateAntagonistSections_();
    void addSection_(
        const std::shared_ptr<DataModel::Tooth>& antagonistTooth, std::shared_ptr<MR::Object> sectionObject );
    void clearOldContours_();

    std::vector<MR::Plane3f> generatePlanesAroundTooth_( const std::shared_ptr<MR::Object>& toothObject ) const;
    std::vector<MR::Plane3f> generatePlanesUsingArch_( const std::shared_ptr<MR::Object>& toothObject ) const;
    std::vector<MR::Plane3f> generatePlanes_( const std::shared_ptr<MR::Object>& toothObject ) const;

    std::vector<std::shared_ptr<DataModel::Tooth>> findAntagonistTeeth_( const std::shared_ptr<MR::Object>& tooth );
    DentalContainer<std::shared_ptr<MR::ObjectMesh>> decimatedCache_;
    void cacheDecimatedMeshes_();
    // Pair taken as plugin is enabled, so sections are cut from same pair whatever becomes active later
    std::shared_ptr<DataModel::JawPair> jawPair_;
    struct Section
    {
        std::shared_ptr<DataModel::Tooth> antagonistTooth;
        std::shared_ptr<MR::Object> object;
    };
    std::vector<Section> sections_;
    std::shared_ptr<MR::Object> movingTooth_;
    ToothID movingToothId_;

    struct AntagonistTeethSectionPluginParams
    {
        bool followTooth = false;
        int sectionCount = -1; // from each side of center, i.e. total planes count = 2 * sectionCount + 1;
                               // if negative all params will be reloaded from config on plugin start
        bool showDecimatedMeshes = false;
        MR::Color decimatedMeshesEdgeColor = MR::Color::white();
        int decimateTargetFaces = 300;
        bool crownOnly = false;
        bool showContours = true;
        bool archMode = true;
        float drLimIrrelevantCrosses = 25.f;
        MLHELPERS_REFLECTED((followTooth)(sectionCount)(showDecimatedMeshes)(decimatedMeshesEdgeColor)(decimateTargetFaces)(crownOnly)(showContours)(archMode)(drLimIrrelevantCrosses))
    } params_;

    boost::signals2::scoped_connection dataConnection_;
    boost::signals2::scoped_connection compassConnection_;
};
