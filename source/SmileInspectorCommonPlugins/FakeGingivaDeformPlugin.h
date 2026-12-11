#pragma once
#include "exports.h"

#include "SmileBasePlugin.h"

#include "DataModel/FakeGingiva.h"

class FakeGingivaDeformPlugin : public SmileListenerPlugin<MR::PreDrawListener>
{
public:
    FakeGingivaDeformPlugin();
    virtual ~FakeGingivaDeformPlugin();

    COREPLUGINS_API static FakeGingivaDeformPlugin* instance();

    virtual void drawDialog( ImGuiContext* ctx ) override;
    virtual bool blocking() const override { return false; }
    // The shape of the fake gingiva, its presets among them, for Settings.
    void drawDeformationParams();
    // What is done to the generated fake gingiva, for Settings.
    void drawPostProcessingParams();

    // Drains the pending-rebuild queue right now (same body as preDraw_), for callers
    // needing up-to-date gingiva mesh outside the render loop. Main thread only.
    COREPLUGINS_API void flushPendingUpdatesNow();
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void preDraw_() override;

    virtual void createDialogStyle_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    FakeGingivaPresets fakeGingivaParametersPresets_;

    // Shared numeric settings for the arch-monotonic and smooth-layer-rings heuristics.
    // Filled by MLHelpers::getConfig at plugin enable time and applied on top of every
    // FakeGingiva's params before generation, so the per-algorithm toggles come from the
    // per-preset / per-case serialized flags while the numerics stay in one config place.
    FakeGingivaAdditionalProcessing::Settings heuristicsSettings_;
    DataModel::CrowdingDetectionSettings crowdingDetectionSettings_;
    DataModel::CrowdingGingivaSettings crowdingGingivaSettings_;

    // the settings a preset does not carry: the config's numerics, and the softness when the preset has none
    void fillPresetFromConfig_( FakeGingivaGeneratorParams& params ) const;
    enum class SettingsGroup
    {
        Deformation,
        PostProcessing
    };
    void drawDisplayControls_();
    void drawJawsSettings_( const SettingsGroup group );
    // presetBase gets the base of a preset chosen, laid on the jaw's frame
    bool drawPresetButtons_(
        FakeGingivaGeneratorParams& params, const JawType jawType,
        std::optional<DataModel::GingivaBaseSettings>& presetBase );
    bool drawPerJawSettings_(
        FakeGingivaGeneratorParams& params, const JawType jawType, const SettingsGroup group,
        std::optional<DataModel::GingivaBaseSettings>& presetBase );
    void updateGingiva_( const std::unordered_map<JawType, bool>& jawsToUpdateMap );
    void connectToSignals_();
    bool addFakeGingivaIfNeededAndSetDeformer_();

    bool showEdges_ = false;
    bool flatShading_ = false;

    std::shared_ptr<DataModel::JawPair> jawPair_;
    std::vector<JawType> availableJawTypes_;
    std::unordered_map<JawType, bool> jawsToUpdateMap_;

    // deform all types of teeth by default (Tooth, Pontic,...)
    DataModel::ExactToothType toothType_ = DataModel::ExactToothType::Any;

    boost::signals2::scoped_connection dataConnection_;
};
