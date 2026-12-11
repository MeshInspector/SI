#pragma once

#include "SmileInspectorCommonPlugins/OcclusogramUtils.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "SmileInspectorBasicUtils/ScanDeviationColoring.h"

namespace Coloring
{
class DistanceColorMap;
}

namespace DataModel
{
class DentalMeshObject;
}

// Quality control of the model preparation: a scan of each jaw - the original one, or the jaw scan - coloured by
// how far another model of the jaw has gone from it: the jaw scan, or the teeth and the gingiva of stage 0
class ScanDeviationPlugin : public SmileListenerNoBlockingPlugin<MR::PreDrawListener>
{
public:
    // A model of a jaw: the first two can carry the map, any can be what the map is measured to. The teeth are
    // those of stage 0, with the gingiva named; the current one is of the type each jaw is set to, which may
    // differ between the jaws - the gingiva scan standing in while a jaw has no gingiva made
    enum class Model
    {
        OriginalScan,
        JawScan,
        TeethAndCurrentGingiva,
        TeethAndRealGingiva,
        TeethAndFakeGingiva
    };

    ScanDeviationPlugin();
private:
    // technical.Plugins.ScanDeviation
    struct VisualModes
    {
        HeatMap::PaletteVisualMode smooth;
        HeatMap::PaletteVisualMode sharp;
        MLHELPERS_REFLECTED(("Smooth", smooth)("Sharp", sharp))
    };
    struct Settings
    {
        // read by the Diagnostics panel, not here: a member only as the block is read whole
        bool showInDiagnostics = true;
        float tolerance = 0.1f;
        bool showValueUnderCursor = true;
        // the opacity the model compared with is shown in over the map, 0..1: its teeth, and the rest of it
        float compareTeethOpacity = 0.6f;
        float compareGingivaOpacity = 0.4f;
        MR::Color labelsColor;
        MR::Color labelsBackgroundColor;
        MR::Vector2f legendWindowPos;
        MR::Vector2f legendWindowSize;
        VisualModes visualModes;
        MLHELPERS_REFLECTED(
            ("ShowInDiagnostics", showInDiagnostics)
            ("Tolerance", tolerance)
            ("ShowValueUnderCursor", showValueUnderCursor)
            ("CompareTeethOpacity", compareTeethOpacity)
            ("CompareGingivaOpacity", compareGingivaOpacity)
            ("LabelsColor", labelsColor)
            ("LabelsBackgroundColor", labelsBackgroundColor)
            ("LegendWindowPos", legendWindowPos)
            ("LegendWindowSize", legendWindowSize)
            ("VisualModes", visualModes) )
    };

    // The base model of a jaw: what was measured on it, and how it looked before the map was put on
    struct JawMap
    {
        JawType jawType = JawType::Unknown;
        std::shared_ptr<DataModel::DentalMeshObject> scan;
        // false while the jaw has not the model to measure to: it then keeps its look, and has no statistics
        bool measured = false;
        // the model the numbers below were measured to; another one chosen since, they are stale
        std::optional<Model> comparedWith;
        MR::VertScalars deviations;
        Coloring::DeviationStatistics statistics;
        MR::ColoringType coloringTypeBackup = MR::ColoringType::SolidColor;
        MR::VertColors colorsBackup;
    };

    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void visibilityOnEnable_() override;
    virtual void visibilityOnDisable_() override;
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual ActiveJaw::Usage jawUsage_() const override { return ActiveJaw::Usage::Both; }
    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void preDraw_() override;

    // makes @p model the one the map is drawn on: the look of the previous one is given back
    void setBaseModel_( const Model model );
    // gives the base models back the look they had
    void restoreBaseLook_();
    // gives one base model back its look; without its colours when its mesh has changed since they were kept
    void restoreLookOf_( const JawMap& jawMap );
    // shows of each jaw its base model, and over it the model compared with, see-through; hides the rest
    void showScansOnly_();
    // gives the objects made see-through by showScansOnly_ back their opacity
    void restoreAlpha_();
    // measures the scans of the jaws chosen against the model as it is now, and colours them; with @p onlyStale
    // a jaw already measured to this model is left as it is
    void recalculate_( const bool onlyStale = false );
    // after the choice of the active jaw changed: the models are those its jaws have, and they are measured
    void followJawChoice_();
    // colours the scans by what was measured, in the mode chosen
    void applyMode_();

    std::shared_ptr<DataModel::JawPair> jawPair_;
    std::vector<JawMap> jaws_;
    Settings settings_;
    HeatMap::Mode mode_ = HeatMap::Mode::Smooth;
    // the model the map is drawn on, and the one it is measured to
    Model baseModel_ = Model::OriginalScan;
    Model model_ = Model::JawScan;
    // the jaws the active jaw named as the dialog was last drawn
    std::vector<JawType> chosenJaws_;
    std::shared_ptr<Coloring::DistanceColorMap> colorMap_;
    // what the plugin hid or showed, as it was before
    std::vector<std::pair<std::shared_ptr<MR::Object>, MR::ViewportMask>> visibilityBackup_;
    // what the plugin made see-through, with the opacity it had
    std::vector<std::pair<std::shared_ptr<MR::VisualObject>, MR::ViewportProperty<uint8_t>>> alphaBackup_;
    // the stage shown when the plugin opened: it measures, and shows, stage 0, and gives this one back as it closes
    DataModel::StageID stageBefore_;
    bool onBiteJumpStageBefore_ = false;
    // true while the plugin holds the stages on stage 0, blocked
    bool holdsStages_ = false;
};
