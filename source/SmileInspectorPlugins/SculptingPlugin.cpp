#include "SculptingPlugin.h"

#include "BrushWidget.h"
#include "SegmentationPlugin.h"
#include "WrapperSurfaceManipulationWidget.h"

#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRViewer/MRRibbonSchema.h"

#include <GLFW/glfw3.h>

namespace
{

SculptingPlugin* sInstance{ nullptr };

auto PresetRadiusValuesJsonKey = "technical.Plugins.SculptingPlugin.SculptingPluginParameters.PresetRadiusValues";
auto PresetForceValuesJsonKey = "technical.Plugins.SculptingPlugin.SculptingPluginParameters.PresetForceValues";
auto PresetRelaxValuesJsonKey = "technical.Plugins.SculptingPlugin.SculptingPluginParameters.PresetRelaxValues";

} // namespace

struct SculptingDialogStyle : public BaseDialogStyle
{
    SculptingDialogStyle()
    {
        infoTooltipText_ =
            _t( "<b>What:</b><br><tab>Manually modify the mesh surface.<br><b>How:</b><br>"
                "<tab>1. Select a mode (Add, Remove, Smooth, etc.).<br>"
                "<tab>2. Pick brush size or use presets (C1/C2).<br>"
                "<tab>3. Adjust Radius and Force.<br>"
                "<tab>4. Apply edits on the model." );
    }
};

SculptingPlugin::SculptingPlugin() : PluginParent( "Sculpting Tools" )
{
    sInstance = this;
}

SculptingPlugin::~SculptingPlugin()
{
    sInstance = nullptr;
}

SculptingPlugin* SculptingPlugin::instance()
{
    return sInstance;
}

void SculptingPlugin::setPickObjectCallback(
    std::function<bool( const std::shared_ptr<MR::VisualObject>& obj )> pickObjectCallback )
{
    pickObjectCallback_ = pickObjectCallback;
    if ( wrapper_ )
        wrapper_->setPickObjectCallback( pickObjectCallback );
}

void SculptingPlugin::setDefaultPickObjectCallback()
{
    pickObjectCallback_ = nullptr;
    if ( wrapper_ )
        wrapper_->setDefaultPickObjectCallback();
}

std::string SculptingPlugin::disableReason_() const
{
    if ( const auto checkCaseOpenedAndEditable = DataModel::checkCaseOpenedAndEditable(); !checkCaseOpenedAndEditable )
        return checkCaseOpenedAndEditable.error();

    return {};
}

void SculptingPlugin::drawDialogContent_( ImGuiContext* )
{
    if ( !wrapper_ )
        return;

    const float menuScaling = MR::UI::scale();

    {
        SI::UI::sectionHeaderInline( _tr( "Tools" ) );

        // has to be calculated outside of a drawer
        const MR::Vector2f buttonSize = { ImGuiHelpers::calcItemWidth( 3 ), 32.f * menuScaling };

        const auto drawLapModeHelper =
            [this, buttonSize](
                const SculptingPluginMode drawnMode, const std::string& iconName, const std::string& buttonName,
                const MR::SurfaceManipulationWidget::WorkMode mrMode, const ImGuiKey shortcut )
        {
            int val = int( mode_ );

            // TODO: add tooltips
            if ( SI::UI::buttonIconicUniqueSvg(
                     SI::UI::ButtonType::Standard, iconName + ".svg", SI::UI::buttonIconSize(), buttonName.c_str(),
                     buttonSize, val, int( drawnMode ), nullptr, nullptr, ImGuiHelpers::IconVAlign::Center, shortcut,
                     true ) )
            {
                mode_ = SculptingPluginMode( val );
                wrapper_->setActive( true, mrMode );
            }

            if ( mode_ == drawnMode )
            {
            }
            else if ( wrapper_->isActive() && mrMode == wrapper_->mode() )
            {
                wrapper_->setActive( false, mrMode );
            }
        };

        drawLapModeHelper(
            SculptingPluginMode::Laplacian, "free_form_tool", s_tr( "Free Form" ) + "##SculptingPlugin",
            MR::SurfaceManipulationWidget::WorkMode::Laplacian, ImGuiKey_F );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Freely sculpt the surface with brush-like deformation." ) );
        ImGui::SameLine();
        drawLapModeHelper(
            SculptingPluginMode::Relax, "smooth_tool", s_tr( "Smooth" ) + "##SculptingPlugin",
            MR::SurfaceManipulationWidget::WorkMode::Relax, ImGuiKey_S );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Smooth out surface irregularities." ) );
        ImGui::SameLine();
        drawLapModeHelper(
            SculptingPluginMode::Add, "add_tool", s_tr( "Add" ) + "##SculptingPlugin",
            MR::SurfaceManipulationWidget::WorkMode::Add, ImGuiKey_A );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Add volume to the selected surface area." ) );

        drawLapModeHelper(
            SculptingPluginMode::Remove, "remove_tool", s_tr( "Remove" ) + "##SculptingPlugin",
            MR::SurfaceManipulationWidget::WorkMode::Remove, ImGuiKey_R );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Subtract volume from the surface." ) );

        ImGui::SameLine();
        drawLapModeHelper(
            SculptingPluginMode::Patch, "patch_tool", s_tr( "Patch" ) + "##SculptingPlugin",
            MR::SurfaceManipulationWidget::WorkMode::Patch, ImGuiKey_P );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Fill in small defects or damaged mesh zones." ) );

        static const std::string tooltip = fmt::format(
            f_tr(
                "Press 1 for {} preset\nPress 2 for {} preset\nPress 3 for {} preset\nPress H to hide surround teeth\n"
                "Ctrl+Scroll to adjust brush radius" ),
            params_.FixedPresetNames.at( 0 ), params_.FixedPresetNames.at( 1 ), params_.FixedPresetNames.at( 2 ) );

        SI::UI::separatorWithInfo( tooltip.c_str() );

        drawPresetsAndSliders_();

        SI::UI::separator();

        const auto protectRegionLabel = s_tr( "Preserve Protected Region" ) + "##SculptingPlugin";
        if ( SI::UI::checkbox( protectRegionLabel.c_str(), &params_.ProtectRegion ) )
        {
            wrapper_->setProtectRegion( params_.ProtectRegion );
        }
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Maintain boundaries of protected areas while sculpting." ) );

        const auto showChangesMapLabel = s_tr( "Show Changes Map" ) + "##SculptingPlugin";
        if ( SI::UI::checkbox( showChangesMapLabel.c_str(), &showDeviations_ ) )
            wrapper_->enableDeviationVisualization( showDeviations_ );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Display a heatmap showing modified regions." ) );

        if ( deleteBrush_ )
        {
            SI::UI::sectionHeaderInline( _tr( "Custom Tools" ) );

            int val = int( mode_ );
            if ( SI::UI::radioButton( ( deleteBrush_->toolName() ).c_str(), &val, int( SculptingPluginMode::Delete ) ) )
            {
                mode_ = SculptingPluginMode::Delete;
                deleteBrush_->setActive( true );
            }
            if ( mode_ == SculptingPluginMode::Delete && deleteBrush_->isActive() )
            {
                deleteBrush_->drawToolParameters();
            }
            if ( mode_ != SculptingPluginMode::Delete && deleteBrush_->isActive() )
            {
                deleteBrush_->setActive( false );
            }
        }
    }
}

void SculptingPlugin::readParametersFromConfig_()
{
    params_ = MLHelpers::getConfig<
        SculptingPluginParameters, "technical.Plugins.SculptingPlugin.SculptingPluginParameters">();

    auto updateValueFromConfig = []<typename ValueType>( auto key, ValueType& value )
    {
        if ( auto jsonValue = MR::Config::instance().getJsonValue( key ) )
        {
            MLHelpers::impl::Config::TypedItem<ValueType> item;
            item.deserialize( jsonValue );
            value = item.value;
        }
    };

    updateValueFromConfig( PresetRadiusValuesJsonKey, params_.PresetRadiusValues );
    updateValueFromConfig( PresetForceValuesJsonKey, params_.PresetForceValues );
    updateValueFromConfig( PresetRelaxValuesJsonKey, params_.PresetRelaxValues );

    stepSize_ = params_.ToolRadiusStep;
    stepForce_ = params_.ToolForceStep;

    std::call_once(
        readOnce_,
        [this]
        {
            mode_ = params_.SculptingPluginDefaultMode;
            showDeviations_ = params_.DefaultEnableDeviationVisualization;
        } );
}

void SculptingPlugin::drawPresetsAndSliders_()
{
    const float menuScaling = MR::UI::scale();

    // has to be calculated outside of a drawer
    const MR::Vector2f buttonSize = { ImGuiHelpers::calcItemWidth( 3 ), 32.f * menuScaling };

    ToolPreset pressedPreset = ToolPreset::None;
    static ToolPreset activeCustomPreset = ToolPreset::None;
    int dummyPressedPresetInt = int( pressedPreset ); // dummy, since we update enum-value directly

    const std::string SculptingSizeToolsTooltip = s_tr( "Quickly set predefined brush radius and force values." );
    if ( SI::UI::buttonUnique(
             SI::UI::ButtonType::Standard, ( params_.FixedPresetNames.at( 0 ) + "##SculptingPlugin" ).c_str(),
             buttonSize, dummyPressedPresetInt, int( ToolPreset::Light ), SculptingSizeToolsTooltip.c_str(), nullptr,
             ImGuiKey_1, true ) )
    {
        pressedPreset = ToolPreset::Light;
        activeCustomPreset = ToolPreset::None;
    }
    ImGui::SameLine();
    if ( SI::UI::buttonUnique(
             SI::UI::ButtonType::Standard, ( params_.FixedPresetNames.at( 1 ) + "##SculptingPlugin" ).c_str(),
             buttonSize, dummyPressedPresetInt, int( ToolPreset::Normal ), SculptingSizeToolsTooltip.c_str(), nullptr,
             ImGuiKey_2, true ) )
    {
        pressedPreset = ToolPreset::Normal;
        activeCustomPreset = ToolPreset::None;
    }
    ImGui::SameLine();
    if ( SI::UI::buttonUnique(
             SI::UI::ButtonType::Standard, ( params_.FixedPresetNames.at( 2 ) + "##SculptingPlugin" ).c_str(),
             buttonSize, dummyPressedPresetInt, int( ToolPreset::Hard ), SculptingSizeToolsTooltip.c_str(), nullptr,
             ImGuiKey_3, true ) )
    {
        pressedPreset = ToolPreset::Hard;
        activeCustomPreset = ToolPreset::None;
    }

    const std::string SculptingToolsClevelTooltip = s_tr( "Save and load custom brush settings." );
    if ( SI::UI::buttonUnique(
             SI::UI::ButtonType::Standard, "C1##SculptingPlugin", buttonSize, dummyPressedPresetInt,
             int( ToolPreset::Custom1 ), SculptingToolsClevelTooltip.c_str(), nullptr, ImGuiKey_4, true ) )
    {
        activeCustomPreset = pressedPreset = ToolPreset::Custom1;
    }
    ImGui::SameLine();
    if ( SI::UI::buttonUnique(
             SI::UI::ButtonType::Standard, "C2##SculptingPlugin", buttonSize, dummyPressedPresetInt,
             int( ToolPreset::Custom2 ), SculptingToolsClevelTooltip.c_str(), nullptr, ImGuiKey_5, true ) )
    {
        activeCustomPreset = pressedPreset = ToolPreset::Custom2;
    }

    auto settings = wrapper_->getSettings();

    // draw sliders
    wrapper_->drawToolParameters();

    if ( mode_ == SculptingPluginMode::Add || mode_ == SculptingPluginMode::Remove )
    {
        const auto relaxLabel = s_tr( "Relax" ) + "##SculptingPlugin";
        if ( SI::UI::slider(
                 relaxLabel.c_str(), settings.relaxForceAfterEdit, 0.0f, 0.5f, "%.3f", ImGuiSliderFlags_AlwaysClamp ) )
        {
            wrapper_->setSettings( settings );
        }
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Adjust post relax." ) );
    }

    if ( activeCustomPreset != ToolPreset::None )
    {
        int index = static_cast<int>( activeCustomPreset ) - 1;

        const auto saveLabel = s_tr( "Save" ) + "##SculptingPlugin";
        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, saveLabel.c_str(), buttonSize, nullptr, nullptr, ImGuiKey_Enter, true ) )
        {
            params_.PresetRadiusValues.at( mode_ )[index] = settings.radius;

            if ( mode_ == SculptingPluginMode::Relax )
            {
                params_.PresetForceValues.at( mode_ )[index] = settings.relaxForce;
            }
            else if ( mode_ == SculptingPluginMode::Add || mode_ == SculptingPluginMode::Remove )
            {
                params_.PresetForceValues.at( mode_ )[index] = settings.editForce;
                params_.PresetRelaxValues.at( mode_ )[index] = settings.relaxForceAfterEdit;
            }

            MR::Config::instance().setJsonValue(
                PresetRadiusValuesJsonKey, MLHelpers::JsonReflection::serializeObject( params_.PresetRadiusValues ) );
            MR::Config::instance().setJsonValue(
                PresetForceValuesJsonKey, MLHelpers::JsonReflection::serializeObject( params_.PresetForceValues ) );
            MR::Config::instance().setJsonValue(
                PresetRelaxValuesJsonKey, MLHelpers::JsonReflection::serializeObject( params_.PresetRelaxValues ) );
            MR::Config::instance().writeToFile();

            activeCustomPreset = ToolPreset::None;
        }
        ImGui::SameLine();
        const auto cancelLabel = s_tr( "Cancel" ) + "##SculptingPlugin";
        if ( SI::UI::button(
                 SI::UI::ButtonType::Cancel, cancelLabel.c_str(), buttonSize, nullptr, nullptr, ImGuiKey_Backspace,
                 true ) )
        {
            settings.radius = params_.PresetRadiusValues.at( mode_ )[index];

            if ( mode_ == SculptingPluginMode::Relax )
            {
                settings.relaxForce = params_.PresetForceValues.at( mode_ )[index];
            }
            else if ( mode_ == SculptingPluginMode::Add || mode_ == SculptingPluginMode::Remove )
            {
                settings.editForce = params_.PresetForceValues.at( mode_ )[index];
                settings.relaxForceAfterEdit = params_.PresetRelaxValues.at( mode_ )[index];
            }

            wrapper_->setSettings( settings );

            activeCustomPreset = ToolPreset::None;
        }
    }

    if ( pressedPreset != ToolPreset::None )
    {
        auto p = getPresetValues( pressedPreset );

        settings.radius = p.radius;

        if ( mode_ == SculptingPluginMode::Add || mode_ == SculptingPluginMode::Remove )
        {
            settings.relaxForceAfterEdit = p.relax;
        }

        if ( p.force )
        {
            if ( mode_ == SculptingPluginMode::Relax )
            {
                settings.relaxForce = p.force.value();
            }
            else
            {
                settings.editForce = p.force.value();
            }
        }
        wrapper_->setSettings( settings );
    }
}

SculptingPlugin::PresetValues SculptingPlugin::getPresetValues( ToolPreset preset ) const
{
    PresetValues p;
    p.radius = params_.DefaultToolRadius;
    p.relax = params_.DefaultPostRelax;

    if ( params_.PresetRadiusValues.find( mode_ ) != params_.PresetRadiusValues.end() )
    {
        p.radius = params_.PresetRadiusValues.at( mode_ )[static_cast<int>( preset ) - 1];
    }

    if ( params_.PresetForceValues.find( mode_ ) != params_.PresetForceValues.end() )
    {
        p.force = params_.PresetForceValues.at( mode_ )[static_cast<int>( preset ) - 1];
    }

    if ( params_.PresetRelaxValues.find( mode_ ) != params_.PresetRelaxValues.end() )
    {
        p.relax = params_.PresetRelaxValues.at( mode_ )[static_cast<int>( preset ) - 1];
    }

    return p;
}

bool mapSculptingPluginModeToSurfaceManipulationWidgetMode(
    const SculptingPluginMode mode, MR::SurfaceManipulationWidget::WorkMode& workMode )
{
    switch ( mode )
    {
    case SculptingPluginMode::Laplacian:
        workMode = MR::SurfaceManipulationWidget::WorkMode::Laplacian;
        break;
    case SculptingPluginMode::Relax:
        workMode = MR::SurfaceManipulationWidget::WorkMode::Relax;
        break;
    case SculptingPluginMode::Add:
        workMode = MR::SurfaceManipulationWidget::WorkMode::Add;
        break;
    case SculptingPluginMode::Remove:
        workMode = MR::SurfaceManipulationWidget::WorkMode::Remove;
        break;
    case SculptingPluginMode::Patch:
        workMode = MR::SurfaceManipulationWidget::WorkMode::Patch;
        break;
    case SculptingPluginMode::None:
        [[fallthrough]];
    case SculptingPluginMode::Delete:
        [[fallthrough]];
    case SculptingPluginMode::Count:
        [[fallthrough]];
    default:
        return false;
    }
    return true;
}

bool SculptingPlugin::onSmilePluginEnable_()
{
    Logs::info( "SculptingPlugin enable" );

    // SP:: turn off delete brush for now
    // deleteBrush_ = std::make_shared<DeleteBrush>();
    wrapper_ = std::make_shared<WrapperSurfaceManipulationWidget>(
        MR::SurfaceManipulationWidget::WorkMode::Laplacian, "MRSurfaceToolWrapper" );
    if ( wrapper_ && pickObjectCallback_ )
        wrapper_->setPickObjectCallback( pickObjectCallback_ );
    ctrlHolded_ = false;
    shiftHolded_ = false;
    readParametersFromConfig_();
    MR::SurfaceManipulationWidget::WorkMode workMode;
    if ( mapSculptingPluginModeToSurfaceManipulationWidgetMode( mode_, workMode ) )
        wrapper_->setActive( true, workMode );
    wrapper_->setProtectRegion( params_.ProtectRegion );
    return true;
}

void SculptingPlugin::createDialogStyle_()
{
    style_ = std::make_unique<SculptingDialogStyle>();
}

bool SculptingPlugin::onSmilePluginDisable_()
{
    if ( wrapper_ )
        wrapper_.reset();
    if ( deleteBrush_ )
        deleteBrush_.reset();

    ctrlHolded_ = false;
    shiftHolded_ = false;
    return true;
}

bool SculptingPlugin::onKeyDown_( int key, int )
{
    if ( key == GLFW_KEY_LEFT_CONTROL || key == GLFW_KEY_RIGHT_CONTROL )
        ctrlHolded_ = true;

    if ( key == GLFW_KEY_LEFT_SHIFT || key == GLFW_KEY_RIGHT_SHIFT )
        shiftHolded_ = true;

    if ( key == GLFW_KEY_Q )
    {
        params_.ProtectRegion = !params_.ProtectRegion;
        wrapper_->setProtectRegion( params_.ProtectRegion );
    }

    return false;
}

bool SculptingPlugin::onKeyUp_( int key, int )
{
    if ( key == GLFW_KEY_LEFT_CONTROL || key == GLFW_KEY_RIGHT_CONTROL )
        ctrlHolded_ = false;

    if ( key == GLFW_KEY_LEFT_SHIFT || key == GLFW_KEY_RIGHT_SHIFT )
        shiftHolded_ = false;

    return false;
}

bool SculptingPlugin::onMouseScroll_( float delta )
{
    if ( !std::isfinite( delta ) )
        return false;
    delta = std::clamp( delta, -10.0f, 10.0f );

    if ( ctrlHolded_ )
    {
        if ( shiftHolded_ )
        {
            auto settings = wrapper_->getSettings();
            if ( settings.workMode == SurfaceManipulationWidget::WorkMode::Add ||
                 settings.workMode == SurfaceManipulationWidget::WorkMode::Remove )
            {
                settings.editForce += delta * stepForce_;
                if ( settings.editForce < stepForce_ )
                {
                    settings.editForce = stepForce_;
                }
                Logs::trace( "Set edit force {}", settings.editForce );
            }
            else if ( settings.workMode == SurfaceManipulationWidget::WorkMode::Relax )
            {
                settings.relaxForce += delta * stepForce_;
                if ( settings.relaxForce < stepForce_ )
                {
                    settings.relaxForce = stepForce_;
                }
                Logs::trace( "Set relax force {}", settings.relaxForce );
            }
            wrapper_->setSettings( settings );
        }
        else
        {
            auto settings = wrapper_->getSettings();
            settings.radius += delta * stepSize_;
            if ( settings.radius < stepSize_ )
            {
                settings.radius = stepSize_;
            }
            wrapper_->setSettings( settings );
        }
        return true;
    }
    return false;
}

MR_REGISTER_RIBBON_ITEM( SculptingPlugin )
