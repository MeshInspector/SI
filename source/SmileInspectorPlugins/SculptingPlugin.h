#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

class IAccumulatingBrush;
class WrapperSurfaceManipulationWidget;

enum class SculptingPluginMode
{
    None = 0,
    Delete,

    // WrapperSurfaceManipulationWidget
    Laplacian,
    Relax,
    Add,
    Remove,
    Patch,

    Count
};
MR_MAKE_FLAG_OPERATORS( SculptingPluginMode )

class SculptingPlugin : public SmileListenerPlugin<MR::KeyDownListener, MR::KeyUpListener, MR::MouseScrollListener>
{
public:
    SMILEINSPECTORPLUGINS_API SculptingPlugin();
    SMILEINSPECTORPLUGINS_API virtual ~SculptingPlugin();
    SMILEINSPECTORPLUGINS_API static SculptingPlugin* instance();

    virtual bool blocking() const override { return false; }

    SMILEINSPECTORPLUGINS_API void setPickObjectCallback(
        std::function<bool( const std::shared_ptr<MR::VisualObject>& obj )> pickObjectCallback );
    SMILEINSPECTORPLUGINS_API void setDefaultPickObjectCallback();
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void createDialogStyle_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;

    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    bool onKeyDown_( int key, int modifier ) override;
    bool onKeyUp_( int key, int modifier ) override;
    bool onMouseScroll_( float delta ) override;
    void readParametersFromConfig_();
    void drawPresetsAndSliders_();

    bool ctrlHolded_ = false;
    bool shiftHolded_ = false;
    enum class ToolPreset
    {
        None = 0,
        Light,
        Normal,
        Hard,
        Custom1,
        Custom2,
        Count = Custom2,
    };
    struct SculptingPluginParameters
    {
        float ToolRadiusStep = .2f;
        float ToolForceStep = .2f;
        bool DefaultEnableDeviationVisualization = false;
        SculptingPluginMode SculptingPluginDefaultMode = SculptingPluginMode::Relax;
        float DefaultToolRadius = 2.0f;
        float DefaultPostRelax = 0.2f;
        std::vector<std::string> FixedPresetNames;
        std::unordered_map<SculptingPluginMode, std::array<float, static_cast<size_t>( ToolPreset::Count )>>
            PresetRadiusValues;
        std::unordered_map<SculptingPluginMode, std::array<float, static_cast<size_t>( ToolPreset::Count )>>
            PresetForceValues;
        std::unordered_map<SculptingPluginMode, std::array<float, static_cast<size_t>( ToolPreset::Count )>>
            PresetRelaxValues;
        bool ProtectRegion = true;
        MLHELPERS_REFLECTED((ToolRadiusStep)(ToolForceStep)(DefaultEnableDeviationVisualization)(SculptingPluginDefaultMode)(DefaultToolRadius)(FixedPresetNames)(PresetRadiusValues)(PresetForceValues)(PresetRelaxValues)(ProtectRegion))
    } params_;
    float stepSize_ = .2f;
    float stepForce_ = .2f;
    bool showDeviations_ = false;
    SculptingPluginMode mode_ = SculptingPluginMode::None;

    struct PresetValues
    {
        float radius = 0;
        std::optional<float> force = std::nullopt;
        float relax = 0;
    };

    PresetValues getPresetValues( ToolPreset preset ) const;

    std::once_flag readOnce_; // to read parameters

    std::shared_ptr<WrapperSurfaceManipulationWidget> wrapper_;
    std::shared_ptr<IAccumulatingBrush> deleteBrush_;
    std::function<bool( const std::shared_ptr<MR::VisualObject>& obj )> pickObjectCallback_ = nullptr;
};
