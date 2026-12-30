#include "ExperimentalCompassPlugin.h"

#include "../DeveloperModePlugin.h"
#include "../Gui2D.h"
#include "../SIUIElements.h"
#include "../SmileBasePlugin.h"
#include "../SmileInspectorPluginsUtils.h"
#include "../UIUtils.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "DataModelUtils/CopyMotionToAnotherTooth.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "Utils/StringUtils.h"

#include "MRMesh/MR2to3.h"
#include "MRMesh/MRChangeXfAction.h"
#include "MRMesh/MRConfig.h"
#include "MRMesh/MRIntersection.h"
#include "MRMesh/MRMatrix3Decompose.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneColors.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/ImGuiMenu.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRColorTheme.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRRibbonButtonDrawer.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonSchema.h"

#include <GLFW/glfw3.h>

// #pragma optimize( "", off )

namespace
{

ExperimentalCompassPlugin* sInstance{ nullptr };

constexpr const char* cChangeConrolXfActionName = "Change control xf";
constexpr const char* cChangeObjectXfActionName = _t( "Transform" );
constexpr float cMaxTranslationMultiplier = 0xC00;
constexpr float cMinScaleForRescale = 1e-6f;

// key for persistant user config
constexpr char cPressingModifierPicksObjectFlagKey[] = "PressingModifierPicksObjectFlagKey";

bool sIsModeKey( int key )
{
    switch ( key )
    {
    case GLFW_KEY_LEFT_ALT:
    case GLFW_KEY_RIGHT_ALT:
    case GLFW_KEY_LEFT_CONTROL:
    case GLFW_KEY_RIGHT_CONTROL:
    case GLFW_KEY_LEFT_SHIFT:
    case GLFW_KEY_RIGHT_SHIFT:
    case GLFW_KEY_SPACE:
        return true;
    default:
        return false;
    }
}

// ImGui's modifiers lag a frame behind the key events: a key let go together with the mouse would still be seen held
bool sIsKeyHeld( int key )
{
    const auto window = MR::getViewerInstance().window;
    return window && glfwGetKey( window, key ) == GLFW_PRESS;
}

} // namespace

struct CompassPluginStyle : BaseDialogStyle
{
    CompassPluginStyle()
    {
        controlWidth_ = MLHelpers::getConfig<float, "technical.ExperimentalCompass.DialogStyle.controlWidth">();
    }
    float controlWidth() { return scaleScreenPoint( controlWidth_ ); }
protected:
    float controlWidth_;
};

ExperimentalCompassPlugin::ExperimentalCompassPlugin() : PluginParent( "Experimental Compass plugin" )
{
    sInstance = this;
    setAvailableCallbackDefault();
}

ExperimentalCompassPlugin::~ExperimentalCompassPlugin()
{
    sInstance = nullptr;
}

ExperimentalCompassPlugin* ExperimentalCompassPlugin::instance()
{
    return sInstance;
}

std::string ExperimentalCompassPlugin::defaultDisableReason()
{
    return s_tr( "No adjustments on any type of objects are allowed at the moment." );
}

std::string ExperimentalCompassPlugin::disableReason_() const
{
    std::string disableReason;
    if ( availableCallback_ )
        disableReason = availableCallback_();

    if ( disableReason.empty() )
    {
        bool available = false;
        for ( const auto& [_, object] : registeredObjects_ )
        {
            if ( !object.availableCompassCallback || object.availableCompassCallback().empty() )
            {
                // no restrictions for registered object
                available = true;
                break;
            }
        }
        if ( !available )
            disableReason = defaultDisableReason();
    }

    return disableReason;
}

bool ExperimentalCompassPlugin::onSmilePluginEnable_()
{
    readRotationModifyer();

    compassSizeQuotientForTeeth_ =
        MLHelpers::getConfig<float, "technical.ExperimentalCompass.compassSizeQuotientForTeeth">();
    compassControlsWidthQuotientForTeeth_ =
        MLHelpers::getConfig<float, "technical.ExperimentalCompass.compassControlsWidthQuotientForTeeth">();
    compassRotationControlsRadiusQuotientForTeeth_ =
        MLHelpers::getConfig<float, "technical.ExperimentalCompass.compassControlsRadiusQuotientForTeeth">();

    compassControlsArrowRadiusQuotient_ =
        MLHelpers::getConfig<float, "technical.ExperimentalCompass.compassControlsArrowRadiusQuotient">();
    compassControlsArrowSizeQuotient_ =
        MLHelpers::getConfig<float, "technical.ExperimentalCompass.compassControlsArrowSizeQuotient">();
    compassControlsSphereRadiusQuotient_ =
        MLHelpers::getConfig<float, "technical.ExperimentalCompass.compassControlsSphereRadiusQuotient">();

    threshold_ = MLHelpers::getConfig<float, "technical.ExperimentalCompass.threshold">();
    pressingModifierPicksObjectFlag_ = MR::Config::instance().hasBool( cPressingModifierPicksObjectFlagKey )
        ? MR::Config::instance().getBool( cPressingModifierPicksObjectFlagKey )
        : MLHelpers::getConfig<bool, "technical.ExperimentalCompass.pressingModifierPicksObject">();

    colorsConfig_.axisXColor =
        MR::Color( MLHelpers::getConfig<MR::Vector4i, "technical.ExperimentalCompass.Colors.axisXColor">() );
    colorsConfig_.axisYColor =
        MR::Color( MLHelpers::getConfig<MR::Vector4i, "technical.ExperimentalCompass.Colors.axisYColor">() );
    colorsConfig_.axisZColor =
        MR::Color( MLHelpers::getConfig<MR::Vector4i, "technical.ExperimentalCompass.Colors.axisZColor">() );

    style_ = std::make_unique<CompassPluginStyle>();

    historyConnection_ = MR::getViewerInstance().getGlobalHistoryStore()->changedSignal.connect(
        [this]( const MR::HistoryStore& store, MR::HistoryStore::ChangeType type, std::shared_ptr<MR::HistoryAction> )
        {
            if ( !fitOnMouseUp_ )
                return;

            if ( type != MR::HistoryStore::ChangeType::PostUndo && type != MR::HistoryStore::ChangeType::PostRedo )
                return;

            if ( type == MR::HistoryStore::ChangeType::PostUndo )
            {
                if ( store.getLastActionName( MR::HistoryAction::Type::Redo ) == cChangeObjectXfActionName )
                    focusOnObject_();
            }
            else if ( type == MR::HistoryStore::ChangeType::PostRedo )
            {
                if ( store.getLastActionName( MR::HistoryAction::Type::Undo ) == cChangeObjectXfActionName )
                    focusOnObject_();
            }
        } );

    return true;
}

bool ExperimentalCompassPlugin::onSmilePluginDisable_()
{
    keepControlsDetached_ = false;
    reset_();
    MR::FilterHistoryByCondition(
        []( const std::shared_ptr<MR::HistoryAction>& action ) { return action->name() == cChangeConrolXfActionName; },
        true );
    historyConnection_.disconnect();

    return true;
}

void ExperimentalCompassPlugin::drawSettings()
{
    const float menuScaling = MR::UI::scale();

    SI::UI::sectionHeaderInline( _tr( "Hotkeys" ) );
    SI::UI::infoFrame( [this] { drawHotkeys_(); } );

    ImGui::PushStyleVar(
        ImGuiStyleVar_FramePadding, { MR::cCheckboxPadding * menuScaling, MR::cCheckboxPadding * menuScaling } );
    const auto advancedHeaderId = s_tr( "Advanced" ) + "##experimental_compass_dialog";
    if ( SI::UI::collapsingHeader( advancedHeaderId.c_str() ) )
    {
        if ( SI::UI::checkbox( _tr( "Pick object on modifier key press" ), &pressingModifierPicksObjectFlag_ ) )
        {
            MR::Config::instance().setBool( cPressingModifierPicksObjectFlagKey, pressingModifierPicksObjectFlag_ );
            MR::Config::instance().writeToFile();
        }
        // for any object: controls turned alone give it another pivot. Nothing picked - nothing to detach from
        {
            const bool detachDisabled = !picked_;
            if ( detachDisabled )
                ImGui::BeginDisabled();
            if ( SI::UI::checkbox( _tr( "Detach controls" ), &detachControls_ ) && !detachControls_ )
                keepControlsDetached_ = false;
            if ( detachDisabled )
            {
                ImGui::EndDisabled();
                ImGuiHelpers::setDisabledTooltipIfHovered( _tr( "No object selected" ) );
            }
        }
        {
            const bool scaleDisabled = !picked_ || !isScalingAllowed_( picked_ );
            if ( scaleDisabled )
            {
                scaleObjectX_ = scaleObjectY_ = scaleObjectZ_ = 1.f;
                ImGui::BeginDisabled();
            }

            const float minScale = MLHelpers::getConfig<float, "technical.ExperimentalCompass.Scale.minScale">();
            const float maxScale = MLHelpers::getConfig<float, "technical.ExperimentalCompass.Scale.maxScale">();

            SI::UI::sectionHeaderInline( _tr( "Scale selected object" ) );
            const auto xLabel = s_tr( "X" ) + "##ExperimentalCompassPlugin_ScaleBuccal";
            const auto yLabel = s_tr( "Y" ) + "##ExperimentalCompassPlugin_ScaleMesial";
            const auto zLabel = s_tr( "Z" ) + "##ExperimentalCompassPlugin_ScaleOcclusal";
            drawScaleSlider_( xLabel.c_str(), scaleObjectX_, "X", 0, minScale, maxScale );
            drawScaleSlider_( yLabel.c_str(), scaleObjectY_, "Y", 1, minScale, maxScale );
            drawScaleSlider_( zLabel.c_str(), scaleObjectZ_, "Z", 2, minScale, maxScale );

            if ( scaleDisabled )
            {
                ImGui::EndDisabled();
                ImGuiHelpers::setDisabledTooltipIfHovered( _tr( "Selected object cannot be scaled" ) );
            }
        }
        // the developer's ones last, in the same section
        drawDeveloperSettings_();
    }
    ImGui::PopStyleVar();
}

void ExperimentalCompassPlugin::drawDeveloperSettings_()
{
    if ( !DeveloperModePlugin::isDeveloperModeEnabled() )
        return;
    const float menuScaling = MR::UI::scale();

    ImGui::Separator();
    bool useDepthTest = widget_.getUseDepthTestForMainControls();
    if ( SI::UI::checkbox( _tr( "useDepthTest" ), &useDepthTest ) )
    {
        widget_.setUseDepthTestForMainControls( useDepthTest );
    }

    ImGui::SetNextItemWidth( style_->controlWidth() );
    if ( MR::UI::drag<MR::RatioUnit>(
             _tr( "Dot threshold (auto hide based on view)" ), threshold_, 0.001f, 0.0f, 0.5f ) )
    {
        widget_.getControls()->setTransformModesValidator( SM::TransformControls::ThresholdDotValidator( threshold_ ) );
    }

    ImGui::Text( "%s", _tr( "For compass on teeth only:" ) );
    if ( SI::UI::slider( _tr( " compass size" ), compassSizeQuotientForTeeth_, 0.5f, 2.f ) )
    {
        if ( picked_ )
            setupCompass_( picked_ );
    }

    if ( picked_ )
    {
        ImGui::Separator();

        auto controls = widget_.getControlsAs<SM::TransformControls>();

        float controlWidth = controls->getWidth();
        float radius = controls->getVisualParams().radius;
        ImGui::SetNextItemWidth( style_->controlWidth() );
        if ( MR::UI::drag<MR::LengthUnit>(
                 _tr( "Controls width" ), controlWidth, controlWidth * 1e-2f, controlWidth * 1e-3f, radius * 0.1f ) )
            controls->setWidth( controlWidth );

        ImGui::PushStyleVar(
            ImGuiStyleVar_FramePadding, { MR::cCheckboxPadding * menuScaling, MR::cCheckboxPadding * menuScaling } );
        if ( SI::UI::checkbox( _tr( "Fit on mouse up" ), &fitOnMouseUp_ ) )
        {
            if ( fitOnMouseUp_ )
                focusOnObject_();
        }
        ImGui::PopStyleVar();

        const auto modeHeaderId = s_tr( "Mode" ) + "##ExperimentalCompassPlugin";
        if ( SI::UI::collapsingHeader( modeHeaderId.c_str(), ImGuiTreeNodeFlags_DefaultOpen ) )
        {
            SM::ControlBit newMask{};
            const std::string xyzStr = "XYZ";

            if ( ImGui::BeginTable( "Checkboxes", 3 ) )
            {
                for ( int i = 0; i < 3; ++i )
                {
                    SM::ControlBit bit = SM::ControlBit( int( SM::ControlBit::RotX ) << i );
                    bool on = bool( widget_.getTransformModeMask() & bit );
                    ImGui::TableNextColumn();
                    SI::UI::checkbox( ( s_tr( "Rot" ) + " " + xyzStr.substr( i, 1 ) ).c_str(), &on );
                    if ( on )
                        newMask |= bit;
                }

                for ( int i = 0; i < 3; ++i )
                {
                    SM::ControlBit bit = SM::ControlBit( int( SM::ControlBit::MoveX ) << i );
                    bool on = bool( widget_.getTransformModeMask() & bit );
                    ImGui::TableNextColumn();
                    SI::UI::checkbox( ( s_tr( "Move" ) + " " + xyzStr.substr( i, 1 ) ).c_str(), &on );
                    if ( on )
                        newMask |= bit;
                }

                ImGui::EndTable();
            }

            updateTransformMode( newMask );
        }
    }
}

void ExperimentalCompassPlugin::drawHotkeys_() const
{
    if ( !ImGui::BeginTable( "##ExperimentalCompassHotkeys", 4 ) )
        return;
    ImGui::TableSetupColumn( "##Action", ImGuiTableColumnFlags_WidthStretch );
    ImGui::TableSetupColumn( "##Plus", ImGuiTableColumnFlags_WidthFixed );
    ImGui::TableSetupColumn( "##Hold", ImGuiTableColumnFlags_WidthFixed );
    ImGui::TableSetupColumn( "##Key", ImGuiTableColumnFlags_WidthFixed );

    // the action, a plus where it goes with the drag, and the key held for it
    const auto drawRow = []( const char* action, const bool withDrag, const std::string& key )
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( action );
        ImGui::TableNextColumn();
        if ( withDrag )
        {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( "+" );
        }
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( _tr( "Hold" ) );
        ImGui::TableNextColumn();
        SI::UI::hintKey( key, {} );
    };

    drawRow( _tr( "Rotation" ), true, rotationModifierMask_ == GLFW_MOD_SHIFT ? "Shift" : "Ctrl" );
    if ( isScalingAllowed_( picked_ ) )
        drawRow( _tr( "Uniform scale" ), true, PlatformUI::getAltButtonName() );
    drawRow( _tr( "Copy motion on symmetrical tooth" ), true, "SPACE" );
    drawRow( _tr( "Downshift" ), false, "Z" );
    drawRow( _tr( "Tooth center" ), false, "Shift+1" );
    drawRow( _tr( "Crown top" ), false, "Shift+2" );
    drawRow( _tr( "Root bottom" ), false, "Shift+3" );
    drawRow( _tr( "Mesial edge" ), false, "Shift+4" );
    drawRow( _tr( "Distal edge" ), false, "Shift+5" );
    ImGui::EndTable();
}

bool ExperimentalCompassPlugin::onMouseDown_( MR::MouseButton btn, [[maybe_unused]] int modifiers )
{
    if ( btn != MR::Viewer::MouseButton::Left )
        return false;

    viewer->select_hovered_viewport();
    initViewportId_ = viewer->getHoveredViewportId();
    MR::Viewport& viewport = viewer->viewport( initViewportId_ );

    auto [obj, pick] = viewport.pick_render_object();
    const auto realPickedObj = onPick_( obj );
    if ( realPickedObj && realPickedObj != picked_ && !resetting_ )
    {
        setupCompass_( realPickedObj );

        CompassEventData data{ picked_ };
        signal( { CompassEvent::Type::ChangeActiveObject, &data } );
    }

    // return false to process event with transform widget
    return false;
}

bool ExperimentalCompassPlugin::onKeyDown_( int key, [[maybe_unused]] int modifier )
{
    // A mode switch would end a held move with the mouse still down; the modes follow the keys held at the release
    if ( shortcutSuspension_ && sIsModeKey( key ) )
    {
        Logs::trace( "Compass: key {} down ignored, a move is in progress", key );
        return false;
    }

    switch ( key )
    {
    case GLFW_KEY_LEFT_ALT:
    case GLFW_KEY_RIGHT_ALT:
        if ( pressingModifierPicksObjectFlag_ )
            pickObjectUnderCurrentMousePosition_();
        break;

    // Ctrl branch (only if rotation modifier is Ctrl)
    case GLFW_KEY_LEFT_CONTROL:
    case GLFW_KEY_RIGHT_CONTROL:
        if ( rotationModifierMask_ == GLFW_MOD_CONTROL )
        {
            if ( pressingModifierPicksObjectFlag_ )
                pickObjectUnderCurrentMousePosition_();
            widget_.setTransformMode( SM::ControlBit::RotMask );
        }
        break;

    // Shift branch (only if rotation modifier is Shift)
    case GLFW_KEY_LEFT_SHIFT:
    case GLFW_KEY_RIGHT_SHIFT:
        if ( rotationModifierMask_ == GLFW_MOD_SHIFT )
        {
            if ( pressingModifierPicksObjectFlag_ )
                pickObjectUnderCurrentMousePosition_();
            widget_.setTransformMode( SM::ControlBit::RotMask );
        }
        break;

    case GLFW_KEY_SPACE:
        objectMode_ = ObjectMode::SymmetricalTooth;
        break;
    case GLFW_KEY_Z:
        downShiftMode_ = true;
        break;
    }
    return false;
}

bool ExperimentalCompassPlugin::onKeyUp_( int key, [[maybe_unused]] int modifier )
{
    if ( shortcutSuspension_ && sIsModeKey( key ) )
    {
        Logs::trace( "Compass: key {} up ignored, a move is in progress", key );
        return false;
    }

    switch ( key )
    {
    case GLFW_KEY_LEFT_ALT:
    case GLFW_KEY_RIGHT_ALT:
        widget_.setTransformMode( SM::ControlBit::MoveMask | SM::ControlBit::ScaleMask );
        break;

    // Ctrl branch (only if rotation modifier is Ctrl)
    case GLFW_KEY_LEFT_CONTROL:
    case GLFW_KEY_RIGHT_CONTROL:
        if ( rotationModifierMask_ == GLFW_MOD_CONTROL )
            widget_.setTransformMode( SM::ControlBit::MoveMask | SM::ControlBit::ScaleMask );
        break;

    // Shift branch (only if rotation modifier is Shift)
    case GLFW_KEY_LEFT_SHIFT:
    case GLFW_KEY_RIGHT_SHIFT:
        if ( rotationModifierMask_ == GLFW_MOD_SHIFT )
            widget_.setTransformMode( SM::ControlBit::MoveMask | SM::ControlBit::ScaleMask );
        break;

    case GLFW_KEY_SPACE:
        objectMode_ = ObjectMode::Default;
        break;
    case GLFW_KEY_Z:
        downShiftMode_ = false;
        break;
    }

    return false;
}

void ExperimentalCompassPlugin::applyHeldKeysModes_()
{
    if ( ( collectModifiersStatus_() & rotationModifierMask_ ) != 0 )
        widget_.setTransformMode( SM::ControlBit::RotMask );
    else
        widget_.setTransformMode( SM::ControlBit::MoveMask | SM::ControlBit::ScaleMask );
    objectMode_ = sIsKeyHeld( GLFW_KEY_SPACE ) ? ObjectMode::SymmetricalTooth : ObjectMode::Default;
    Logs::trace(
        "Compass: modes from the keys held, modifiers {:#x}, symmetrical tooth {}", collectModifiersStatus_(),
        objectMode_ == ObjectMode::SymmetricalTooth );
}

int ExperimentalCompassPlugin::collectModifiersStatus_() const
{
    int mods = 0;
    if ( sIsKeyHeld( GLFW_KEY_LEFT_CONTROL ) || sIsKeyHeld( GLFW_KEY_RIGHT_CONTROL ) )
        mods |= GLFW_MOD_CONTROL;
    if ( sIsKeyHeld( GLFW_KEY_LEFT_SHIFT ) || sIsKeyHeld( GLFW_KEY_RIGHT_SHIFT ) )
        mods |= GLFW_MOD_SHIFT;
    if ( sIsKeyHeld( GLFW_KEY_LEFT_ALT ) || sIsKeyHeld( GLFW_KEY_RIGHT_ALT ) )
        mods |= GLFW_MOD_ALT;
    if ( sIsKeyHeld( GLFW_KEY_LEFT_SUPER ) || sIsKeyHeld( GLFW_KEY_RIGHT_SUPER ) )
        mods |= GLFW_MOD_SUPER;

    return mods;
}

std::function<std::string()> ExperimentalCompassPlugin::getDefaultAvailableCallback() const
{
    return []()
    {
        if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
            return checkCaseOpened.error();
        if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
            return checkCaseEditable.error();
        if ( const auto checkRevisionEditable = DataModel::checkRevisionEditable( DataModel::getActiveJawPair() );
             !checkRevisionEditable )
            return checkRevisionEditable.error();

        return std::string{};
    };
}

void ExperimentalCompassPlugin::setAvailableCallbackDefault()
{
    setAvailableCallback( getDefaultAvailableCallback() );
}

int ExperimentalCompassPlugin::registerObject( SetupObject object )
{
    if ( !object.pick )
        return -1;

    static int key = 0;
    registeredObjects_[++key] = std::move( object );
    return key;
}

void ExperimentalCompassPlugin::unregisterObject( const int key )
{
    if ( picked_ && picked_.key == key )
        reset_();
    registeredObjects_.erase( key );
}

void ExperimentalCompassPlugin::pickObject( std::shared_ptr<MR::VisualObject> obj )
{
    const auto realPickedObj = onPick_( obj );
    // A pick made from a handler inside reset_ would be cleared by it, keeping the new object's subscription
    if ( realPickedObj && realPickedObj != picked_ && !resetting_ )
    {
        setupCompass_( realPickedObj );

        CompassEventData data{ picked_ };
        signal( { CompassEvent::Type::ChangeActiveObject, &data } );
    }
    else
    {
        // method of  base class MR::MoveObjectByMouseImpl
        cancel();
    }
}

void ExperimentalCompassPlugin::setControlThresholdDot( float thresholdDot )
{
    widget_.getControls()->setTransformModesValidator(
        SM::TransformControls::ThresholdDotValidator( std::clamp( thresholdDot, 0.0f, 1.0f ) ) );
}

void ExperimentalCompassPlugin::setControlsXf( const MR::AffineXf3f& xf )
{
    auto obj = widget_.getRootObject();
    if ( !obj )
        return;

    if ( isHistoryEnabled_( picked_ ) )
        AppendHistory<SM::ObjectTransformWidget::ChangeXfAction>( cChangeConrolXfActionName, widget_ );

    widget_.setControlsXf( xf );
}

MR::AffineXf3f ExperimentalCompassPlugin::getControlsXf() const
{
    auto obj = widget_.getRootObject();
    if ( !obj )
        return {};
    return obj->xf();
}

MR::AffineXf3f ExperimentalCompassPlugin::getCompassBasis() const
{
    if ( !picked_ )
        return {};

    return picked_.obj->worldXf().inverse() * widget_.getControlsXf();
}

bool ExperimentalCompassPlugin::keepsControlsOrientation_() const
{
    if ( !picked_ || picked_.key <= 0 )
        return false;
    const auto& keep = registeredObjects_.at( picked_.key ).keepControlsOrientationCallback;
    return keep && keep( picked_.obj );
}

MR::AffineXf3f ExperimentalCompassPlugin::turnedControlsXf_(
    const MR::AffineXf3f& addXf, const MR::AffineXf3f& controlsXf ) const
{
    const MR::AffineXf3f turned = addXf * controlsXf;
    // origin goes with object, axes stay as they were
    return keepsControlsOrientation_() ? MR::AffineXf3f( controlsXf.A, turned.b ) : turned;
}

void ExperimentalCompassPlugin::setTranslateTooltipCallback( std::function<void( float )> callback )
{
    widget_.setTranslateTooltipCallback( callback );
}

void ExperimentalCompassPlugin::setRotateTooltipCallback( std::function<void( float )> callback )
{
    widget_.setRotateTooltipCallback( callback );
}

void ExperimentalCompassPlugin::setAvailableCallback( AvailableCompassCallback availableCallback )
{
    availableCallback_ = std::move( availableCallback );
}

void ExperimentalCompassPlugin::setCustomGetHotKeyStepCallback( GetHotKeyStepCallback callbak )
{
    customGetHotKeyStepCallback_ = std::move( callbak );
}

void ExperimentalCompassPlugin::updateTransformMode( SM::ControlBit mask )
{
    widget_.setTransformMode( mask );
}

void ExperimentalCompassPlugin::focusOnObject_()
{
    if ( const auto visualObject = std::dynamic_pointer_cast<MR::VisualObject>( picked_.obj ) )
    {
        MR::getViewerInstance().preciseFitDataViewport(
            MR::ViewportMask::all(),
            MR::FitDataParams( 0.5f, false, MR::FitMode::CustomObjectsList, { visualObject } ) );
    }
}

ExperimentalCompassPlugin::Pick ExperimentalCompassPlugin::onPick_( const std::shared_ptr<MR::VisualObject>& obj )
{
    ExperimentalCompassPlugin::Pick result;

    if ( obj )
    {
        for ( auto it = registeredObjects_.rbegin(); it != registeredObjects_.rend(); ++it )
        {
            std::shared_ptr<MR::Object> realObject = obj;
            if ( it->second.getRealPickedObject )
                realObject = it->second.getRealPickedObject( obj );

            if ( !realObject || !realObject->parent() )
                continue;

            if ( it->second.pick && it->second.pick( realObject ) )
            {
                result = { realObject, it->first };
                break;
            }
        }
    }
    return result;
}

namespace
{

std::shared_ptr<DataModel::Tooth> sGetSymmetricalTooth( const std::shared_ptr<MR::Object>& obj )
{
    const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( obj );
    if ( !tooth )
        return nullptr;

    return DataModel::getSymmetricalTooth( tooth );
}

} // namespace

bool ExperimentalCompassPlugin::isHistoryEnabled_( const Pick& picked ) const
{
    bool historyEnabled = false;
    if ( picked && registeredObjects_.contains( picked.key ) )
    {
        historyEnabled = registeredObjects_.at( picked.key ).historyEnabled;
    }
    return historyEnabled;
}

bool ExperimentalCompassPlugin::isScalingAllowed_( const Pick& picked ) const
{
    if ( picked.key && registeredObjects_.contains( picked.key ) )
    {
        const auto& setupCompassScalingAllowedCallback =
            registeredObjects_.at( picked.key ).setupCompassScalingAllowedCallback;
        if ( setupCompassScalingAllowedCallback )
            return setupCompassScalingAllowedCallback( picked_.obj );
    }
    return true;
}

void ExperimentalCompassPlugin::startMovement_()
{
    if ( !picked_ )
        return;

    // turn off process change objects xf signal during moving
    disconnectChangeXfSignal_();
    if ( isHistoryEnabled_( picked_ ) )
    {
        moveWidgetAction_ =
            std::make_shared<SM::ObjectTransformWidget::ChangeXfAction>( cChangeConrolXfActionName, widget_ );
        moveObjectAction_ = std::make_shared<MR::ChangeXfAction>( "Transform object", picked_.obj );
        if ( ( objectMode_ == ObjectMode::SymmetricalTooth ) && ( sGetSymmetricalTooth( picked_.obj ) != nullptr ) )
            anotherObjectAction_ =
                std::make_shared<MR::ChangeXfAction>( "Transform object", sGetSymmetricalTooth( picked_.obj ) );
    }
    CompassEventStartModifyData data{ { picked_ }, moveWidgetAction_ };
    signal( { CompassEvent::Type::StartModify, &data } );
}

void ExperimentalCompassPlugin::processMovement_( const MR::AffineXf3f& addXf, const bool objectMoveByMouse )
{
    if ( !picked_ )
        return;

    if ( isHistoryEnabled_( picked_ ) )
    {
        if ( detachControls_ )
        {
            if ( moveWidgetAction_ )
            {
                AppendHistory( moveWidgetAction_ );
                moveWidgetAction_.reset();
                moveObjectAction_.reset();
                anotherObjectAction_.reset();
            }
        }
        else
        {
            if ( moveWidgetAction_ && moveObjectAction_ )
            {
                SCOPED_HISTORY( cChangeObjectXfActionName );
                AppendHistory( moveWidgetAction_ );
                AppendHistory( moveObjectAction_ );
                AppendHistory( anotherObjectAction_ );
                moveWidgetAction_.reset();
                moveObjectAction_.reset();
                anotherObjectAction_.reset();
            }
        }
    }

    if ( !detachControls_ )
    {
        std::vector<std::shared_ptr<MR::Object>> alsoModifiedObjs;
        if ( objectMode_ == ObjectMode::SymmetricalTooth )
        {
            if ( auto symmetricalTooth = sGetSymmetricalTooth( picked_.obj ) )
            {
                DataModelUtils::copyMotionToAnotherObject( picked_.obj, symmetricalTooth, addXf );
                alsoModifiedObjs.emplace_back( std::move( symmetricalTooth ) );
            }
        }

        if ( objectMoveByMouse )
            changingXfFromMouseMove_ = true;

        picked_.obj->setWorldXf( addXf * picked_.obj->worldXf() );

        if ( objectMoveByMouse )
            changingXfFromMouseMove_ = false;

        CompassEventProcessModifyData data{ { picked_ }, alsoModifiedObjs, addXf };
        signal( { CompassEvent::Type::ProcessModify, &data } );
    }
}

void ExperimentalCompassPlugin::endMovement_( const bool objectMoved )
{
    if ( objectMoved )
    {
        std::vector<std::shared_ptr<MR::Object>> alsoModifiedObjs;
        if ( objectMode_ == ObjectMode::SymmetricalTooth )
        {
            if ( auto symmetricalTooth = sGetSymmetricalTooth( picked_.obj ) )
                alsoModifiedObjs.emplace_back( std::move( symmetricalTooth ) );
        }

        CompassEventEndModifyData data{ { picked_ }, alsoModifiedObjs };
        signal( { CompassEvent::Type::EndModify, &data } );
    }
    // Object moved with xf signal off, so point drawn for rotation follows it here
    if ( picked_ )
        xfCenterPoint_ = picked_.obj->worldXf()( centerPoint_ );
    connectChangeXfSignal_();
}

void ExperimentalCompassPlugin::setupCompass_( Pick picked )
{
    // A refresh on the picked object (its xf changed) keeps it picked, so listeners are not told it was let go
    if ( picked == picked_ )
        resetControls_();
    else
        reset_();
    picked_ = picked;
    detachControls_ = keepControlsDetached_;

    auto objXf = picked_.obj->worldXf();
    MR::Box3f bbox;
    if ( const auto visualObject = std::dynamic_pointer_cast<MR::VisualObject>( picked_.obj ) )
        bbox = visualObject->getBoundingBox();

    if ( picked.key > 0 )
    {
        const auto& setupObject = registeredObjects_.at( picked.key );
        const auto& setupCompassCallback = setupObject.setupCompassCallback;
        if ( setupCompassCallback )
            setupCompassCallback( picked_.obj, bbox, objXf );

        widget_.setDefaultAvailableControls( setupObject.defaultAvailableControls );
    }

    connectChangeXfSignal_();

    if ( picked_.obj->asType<DataModel::Tooth>() )
    {
        bbox = MR::transformed( bbox, MR::AffineXf3f::linear( MR::Matrix3f::scale( compassSizeQuotientForTeeth_ ) ) );
    }

    centerPoint_ = ( picked_.obj->worldXf().inverse() * objXf )( bbox.center() );
    xfCenterPoint_ = picked_.obj->worldXf()( centerPoint_ );

    Logs::trace(
        "Create XF control with basis {}", MLHelpers::JsonReflection::serializeObject( objXf ).toStyledString() );

    widget_.create( bbox, objXf );
    widget_.setKeepControlsOrientation( keepsControlsOrientation_() );
    auto& controls = *widget_.getControlsAs<SM::TransformControls>();
    controls.setPickThrough( true );
    controls.setTransformModesValidator( SM::TransformControls::ThresholdDotValidator( threshold_ ) );

    // override default params
    auto paramsCopy = controls.getVisualParams();
    paramsCopy.translationColors[size_t( MR::Axis::X )] = colorsConfig_.axisXColor;
    paramsCopy.translationColors[size_t( MR::Axis::Y )] = colorsConfig_.axisYColor;
    paramsCopy.translationColors[size_t( MR::Axis::Z )] = colorsConfig_.axisZColor;
    paramsCopy.rotationColors[size_t( MR::Axis::X )] = colorsConfig_.axisXColor;
    paramsCopy.rotationColors[size_t( MR::Axis::Y )] = colorsConfig_.axisYColor;
    paramsCopy.rotationColors[size_t( MR::Axis::Z )] = colorsConfig_.axisZColor;

    paramsCopy.coneRadiusFactor = compassControlsArrowRadiusQuotient_;
    paramsCopy.coneSizeFactor = compassControlsArrowSizeQuotient_;
    paramsCopy.sphereRadiusFactor = compassControlsSphereRadiusQuotient_;
    controls.setVisualParams( paramsCopy );

    widget_.setUseDepthTestForMainControls( false );
    widget_.followObjVisibility( picked_.obj );

    if ( picked_.obj->asType<DataModel::Tooth>() )
    {
        controls.setWidth( compassControlsWidthQuotientForTeeth_ * controls.getWidth() );
        // update() is called inside
        controls.setRotatingControlsRadiusQuotient( compassRotationControlsRadiusQuotientForTeeth_ );
    }
    else
    {
        controls.update();
    }

    // default - only moves to see only small amount of controls
    // controls for scale are also controls for view setting via double click!
    widget_.setAllowScaling( isScalingAllowed_( picked_ ) );
    widget_.setTransformMode( SM::ControlBit::MoveMask | SM::ControlBit::ScaleMask );

    widget_.setStartModifyCallback(
        [this]()
        {
            Logs::trace( "Compass: handle move started" );
            objectMoved_ = false;
            // Undo or a stage switch in the middle would move the object from under the move that goes on
            shortcutSuspension_.emplace( Shortcuts::getShortcutManager() );
            startMovement_();
        } );
    widget_.setApproveXfCallback(
        [&, bbox]( const MR::AffineXf3f& addXf )
        {
            if ( !detachControls_ )
            {
                const auto globalXf = addXf * picked_.obj->worldXf();
                const auto xfLocalNew =
                    picked_.obj->parent() ? picked_.obj->parent()->worldXf().inverse() * globalXf : globalXf;
                auto wbsize = transformed( bbox, globalXf ).size();
                auto minSizeDim = wbsize.length();
                if ( minSizeDim == 0 )
                    minSizeDim = 1.f;
                for ( auto i = 0; i < 3; i++ )
                {
                    if ( std::abs( xfLocalNew.b[i] ) > cMaxTranslationMultiplier * minSizeDim )
                    {
                        Logs::warn( "Object translation limits exceeded" );
                        return false;
                    }
                }
            }
            return true;
        } );
    widget_.setAddXfCallback(
        [&]( const MR::AffineXf3f& addXf )
        {
            processMovement_( addXf, false );
            objectMoved_ = true;
        } );
    widget_.setTranslateTooltipCallback(
        []( float shift )
        {
            auto drawList = ImGui::GetBackgroundDrawList();
            auto line = fmt::format( "{:.4}", shift );
            auto size = ImGui::CalcTextSize( line.c_str() );
            size.x += 2.0f * ImGui::GetStyle().WindowPadding.x;
            size.y += 2.0f * ImGui::GetStyle().WindowPadding.y;
            auto pos = ImGui::GetIO().MousePos;
            pos.y -= ( ImGui::GetFontSize() + ImGui::GetStyle().WindowPadding.y );
            drawList->AddRectFilled(
                pos, ImVec2( pos.x + size.x, pos.y + size.y ),
                MR::ColorTheme::getRibbonColor( MR::ColorTheme::RibbonColorsType::FrameBackground ).getUInt32(), 5.0f );
            pos.x += ImGui::GetStyle().WindowPadding.x;
            pos.y += ImGui::GetStyle().WindowPadding.y;
            drawList->AddText(
                pos, MR::ColorTheme::getRibbonColor( MR::ColorTheme::RibbonColorsType::Text ).getUInt32(),
                line.c_str() );
        } );
    widget_.setRotateTooltipCallback(
        []( float ang )
        {
            auto drawList = ImGui::GetBackgroundDrawList();
            auto line = fmt::format( "{:.4}", ang * 180.0f / MR::PI_F );
            line += char( -62 ); // this is needed to correctly render degree symbol
            line += char( -80 ); // this is degree symbol
            auto size = ImGui::CalcTextSize( line.c_str() );
            size.x += 2.0f * ImGui::GetStyle().WindowPadding.x;
            size.y += 2.0f * ImGui::GetStyle().WindowPadding.y;
            auto pos = ImGui::GetIO().MousePos;
            pos.y -= ( ImGui::GetFontSize() + ImGui::GetStyle().WindowPadding.y );
            drawList->AddRectFilled(
                pos, ImVec2( pos.x + size.x, pos.y + size.y ),
                MR::ColorTheme::getRibbonColor( MR::ColorTheme::RibbonColorsType::FrameBackground ).getUInt32(), 5.0f );
            pos.x += ImGui::GetStyle().WindowPadding.x;
            pos.y += ImGui::GetStyle().WindowPadding.y;
            drawList->AddText(
                pos, MR::ColorTheme::getRibbonColor( MR::ColorTheme::RibbonColorsType::Text ).getUInt32(),
                line.c_str() );
        } );
    fitOnMouseUp_ = false;
    widget_.setStopModifyCallback(
        [this]
        {
            Logs::trace( "Compass: handle move ended, object moved {}", objectMoved_ );
            if ( fitOnMouseUp_ )
                focusOnObject_();

            endMovement_( objectMoved_ );
            objectMoved_ = false;
            shortcutSuspension_.reset();
            // The widget showed only the held control; bring back the ones of the keys held now
            applyHeldKeysModes_();
        } );

    widget_.setDoubleClickOnSphereCallback(
        [this]
        {
            if ( const auto visualObject = std::dynamic_pointer_cast<MR::VisualObject>( picked_.obj ) )
            {
                auto hoveredViewportId = MR::getViewerInstance().getHoveredViewportId();
                auto& vp = MR::getViewerInstance().viewport( hoveredViewportId );

                MR::FitDataParams fitParams;
                fitParams.factor = 0.8f;
                fitParams.mode = MR::FitMode::CustomObjectsList;
                fitParams.objsList = { visualObject };
                vp.preciseFitDataToScreenBorder( fitParams );
            }
        } );

    // If we are switching to another object with mouse but user keeps modifiers pressed
    // we want keep current way of editing objects.
    // Quick ugly way is to pretend user pressed key again.
    for ( const int key :
          { GLFW_KEY_LEFT_CONTROL, GLFW_KEY_RIGHT_CONTROL, GLFW_KEY_LEFT_ALT, GLFW_KEY_RIGHT_ALT, GLFW_KEY_LEFT_SHIFT,
            GLFW_KEY_RIGHT_SHIFT } )
    {
        if ( sIsKeyHeld( key ) )
            onKeyDown_( key, 0 );
    }
}

void ExperimentalCompassPlugin::reset_()
{
    const bool wasResetting = std::exchange( resetting_, true );
    resetControls_();

    CompassEventData data{ picked_ };
    signal( { CompassEvent::Type::ResetActiveObject, &data } );

    picked_.reset();
    resetting_ = wasResetting;
}

void ExperimentalCompassPlugin::resetControls_()
{
    const bool wasResetting = std::exchange( resetting_, true );
    moveWidgetAction_.reset();
    moveObjectAction_.reset();
    disconnectChangeXfSignal_();
    cancel();
    finishObjectDrag_();
    // A held handle ends its move inside, and endMovement_ subscribes to the picked object again
    widget_.reset();
    disconnectChangeXfSignal_();
    shortcutSuspension_.reset();
    resetting_ = wasResetting;
}

bool ExperimentalCompassPlugin::isControlHovered() const
{
    const auto controls = widget_.getControls();
    return controls && controls->getHoveredControl() != SM::ControlBit::None;
}

void ExperimentalCompassPlugin::setupCompass()
{
    if ( picked_ && !resetting_ )
        setupCompass_( picked_ );
}

void ExperimentalCompassPlugin::keepControlsDetached( bool keep )
{
    keepControlsDetached_ = keep;
    detachControls_ = keep;
}

void ExperimentalCompassPlugin::moveLeftOnScreen_( Speed speed )
{
    moveFor_(
        getXfStep_( false, SM::ControlBit::None, ScreenMovementType::Translation, speed ) *
        viewer->viewport().getRightDirection() );
}

void ExperimentalCompassPlugin::moveRightOnScreen_( Speed speed )
{
    moveFor_(
        getXfStep_( true, SM::ControlBit::None, ScreenMovementType::Translation, speed ) *
        viewer->viewport().getRightDirection() );
}

void ExperimentalCompassPlugin::moveUpOnScreen_( Speed speed )
{
    moveFor_(
        getXfStep_( true, SM::ControlBit::None, ScreenMovementType::Translation, speed ) *
        viewer->viewport().getUpDirection() );
}

void ExperimentalCompassPlugin::moveDownOnScreen_( Speed speed )
{
    moveFor_(
        getXfStep_( false, SM::ControlBit::None, ScreenMovementType::Translation, speed ) *
        viewer->viewport().getUpDirection() );
}

bool ExperimentalCompassPlugin::hotkeyAction( HotkeyActions action, Speed speed )
{ // Dispatch to the corresponding private handler.

    if ( ( !picked_ ) || ( ( !widget_.getRootObject() ) ) )
    {
        Logs::debug( "Skip hotkey in eMRS. No controls setup yet" );
        return false;
    }

    switch ( action )
    {
    case HotkeyActions::movePlusX:
        movePlusX_( speed );
        return true;
    case HotkeyActions::moveMinusX:
        moveMinusX_( speed );
        return true;
    case HotkeyActions::movePlusY:
        movePlusY_( speed );
        return true;
    case HotkeyActions::moveMinusY:
        moveMinusY_( speed );
        return true;
    case HotkeyActions::movePlusZ:
        movePlusZ_( speed );
        return true;
    case HotkeyActions::moveMinusZ:
        moveMinusZ_( speed );
        return true;

    case HotkeyActions::rotPlusX:
        rotPlusX_( speed );
        return true;
    case HotkeyActions::rotMinusX:
        rotMinusX_( speed );
        return true;

    case HotkeyActions::rotPlusY:
        rotPlusY_( speed );
        return true;
    case HotkeyActions::rotMinusY:
        rotMinusY_( speed );
        return true;

    case HotkeyActions::rotPlusZ:
        rotPlusZ_( speed );
        return true;
    case HotkeyActions::rotMinusZ:
        rotMinusZ_( speed );
        return true;
    case HotkeyActions::moveLeftOnScreen:
        moveLeftOnScreen_( speed );
        return true;
    case HotkeyActions::moveRightOnScreen:
        moveRightOnScreen_( speed );
        return true;
    case HotkeyActions::moveUpOnScreen:
        moveUpOnScreen_( speed );
        return true;
    case HotkeyActions::moveDownOnScreen:
        moveDownOnScreen_( speed );
        return true;
    }

    Logs::error( "Unknown action in eMRS: {}", (int)( action ) );
    return false;
}

void ExperimentalCompassPlugin::movePlusX_( Speed speed )
{
    const MR::AffineXf3f xfControls = widget_.getControlsXf();
    const MR::Vector3f plusX = xfControls.A * MR::Vector3f::plusX();
    moveFor_( getXfStep_( true, SM::ControlBit::MoveX, ScreenMovementType::None, speed ) * plusX );
}

void ExperimentalCompassPlugin::moveMinusX_( Speed speed )
{
    const MR::AffineXf3f xfControls = widget_.getControlsXf();
    const MR::Vector3f plusX = xfControls.A * MR::Vector3f::plusX();
    moveFor_( getXfStep_( false, SM::ControlBit::MoveX, ScreenMovementType::None, speed ) * plusX );
}

void ExperimentalCompassPlugin::movePlusY_( Speed speed )
{
    const MR::AffineXf3f xfControls = widget_.getControlsXf();
    const MR::Vector3f plusY = xfControls.A * MR::Vector3f::plusY();
    moveFor_( getXfStep_( true, SM::ControlBit::MoveY, ScreenMovementType::None, speed ) * plusY );
}

void ExperimentalCompassPlugin::moveMinusY_( Speed speed )
{
    const MR::AffineXf3f xfControls = widget_.getControlsXf();
    const MR::Vector3f plusY = xfControls.A * MR::Vector3f::plusY();
    moveFor_( getXfStep_( false, SM::ControlBit::MoveY, ScreenMovementType::None, speed ) * plusY );
}

void ExperimentalCompassPlugin::movePlusZ_( Speed speed )
{
    const MR::AffineXf3f xfControls = widget_.getControlsXf();
    const MR::Vector3f plusZ = xfControls.A * MR::Vector3f::plusZ();
    moveFor_( getXfStep_( true, SM::ControlBit::MoveZ, ScreenMovementType::None, speed ) * plusZ );
}

void ExperimentalCompassPlugin::moveMinusZ_( Speed speed )
{
    const MR::AffineXf3f xfControls = widget_.getControlsXf();
    const MR::Vector3f plusZ = xfControls.A * MR::Vector3f::plusZ();
    moveFor_( getXfStep_( false, SM::ControlBit::MoveZ, ScreenMovementType::None, speed ) * plusZ );
}

void ExperimentalCompassPlugin::rotPlusX_( Speed speed )
{
    const MR::AffineXf3f xfControls = widget_.getControlsXf();
    const MR::Vector3f rotDir = xfControls.A * MR::Vector3f::plusX();
    const float angle = getXfStep_( true, SM::ControlBit::RotX, ScreenMovementType::None, speed );
    const MR::AffineXf3f rotXf =
        MR::AffineXf3f::xfAround( MR::Matrix3f::rotation( rotDir, angle ), xfControls( MR::Vector3f() ) );
    rotFor_( rotXf );
}

void ExperimentalCompassPlugin::rotMinusX_( Speed speed )
{
    const MR::AffineXf3f xfControls = widget_.getControlsXf();
    const MR::Vector3f rotDir = xfControls.A * MR::Vector3f::plusX();
    const float angle = getXfStep_( false, SM::ControlBit::RotX, ScreenMovementType::None, speed );
    const MR::AffineXf3f rotXf =
        MR::AffineXf3f::xfAround( MR::Matrix3f::rotation( rotDir, angle ), xfControls( MR::Vector3f() ) );
    rotFor_( rotXf );
}

void ExperimentalCompassPlugin::rotPlusY_( Speed speed )
{
    const MR::AffineXf3f xfControls = widget_.getControlsXf();
    const MR::Vector3f rotDir = xfControls.A * MR::Vector3f::plusY();
    const float angle = getXfStep_( true, SM::ControlBit::RotY, ScreenMovementType::None, speed );
    MR::AffineXf3f rotXf =
        MR::AffineXf3f::xfAround( MR::Matrix3f::rotation( rotDir, angle ), xfControls( MR::Vector3f() ) );
    rotFor_( rotXf );
}

void ExperimentalCompassPlugin::rotMinusY_( Speed speed )
{
    const MR::AffineXf3f xfControls = widget_.getControlsXf();
    const MR::Vector3f rotDir = xfControls.A * MR::Vector3f::plusY();
    const float angle = getXfStep_( false, SM::ControlBit::RotY, ScreenMovementType::None, speed );
    const MR::AffineXf3f rotXf =
        MR::AffineXf3f::xfAround( MR::Matrix3f::rotation( rotDir, angle ), xfControls( MR::Vector3f() ) );
    rotFor_( rotXf );
}

void ExperimentalCompassPlugin::rotPlusZ_( Speed speed )
{
    const MR::AffineXf3f xfControls = widget_.getControlsXf();
    const MR::Vector3f rorDir = xfControls.A * MR::Vector3f::plusZ();
    const float angle = getXfStep_( true, SM::ControlBit::RotZ, ScreenMovementType::None, speed );
    const MR::AffineXf3f rotXf =
        MR::AffineXf3f::xfAround( MR::Matrix3f::rotation( rorDir, angle ), xfControls( MR::Vector3f() ) );
    rotFor_( rotXf );
}

void ExperimentalCompassPlugin::rotMinusZ_( Speed speed )
{
    MR::AffineXf3f xfControls = widget_.getControlsXf();
    MR::Vector3f rorDir = xfControls.A * MR::Vector3f::plusZ();
    const float angle = getXfStep_( false, SM::ControlBit::RotZ, ScreenMovementType::None, speed );
    MR::AffineXf3f rotXf =
        MR::AffineXf3f::xfAround( MR::Matrix3f::rotation( rorDir, angle ), xfControls( MR::Vector3f() ) );
    rotFor_( rotXf );
}

void ExperimentalCompassPlugin::connectChangeXfSignal_()
{
    if ( !picked_ )
        return;
    xfChangedConnection_ = picked_.obj->worldXfChangedSignal.connect( [this]() { setupCompass(); } );
}

void ExperimentalCompassPlugin::disconnectChangeXfSignal_()
{
    xfChangedConnection_.disconnect();
}

bool ExperimentalCompassPlugin::onDragStart_( MR::MouseButton btn, int modifiers )
{
    objectMoved_ = false;

    if ( !picked_ )
        return false;

    if ( initViewportId_ != viewer->getHoveredViewportId() )
        return false;

    xfChanged_ = false;
    const auto res = /*MoveObjectByMouseImpl::*/ onMouseDown( btn, modifiers );
    if ( res )
    {
        Logs::trace( "Compass: object drag started" );
        draggingObject_ = true;
        shortcutSuspension_.emplace( Shortcuts::getShortcutManager() );
        startMovement_();
    }
    return res;
}

bool ExperimentalCompassPlugin::onDrag_( int x, int y )
{
    if ( !picked_ )
    {
        // method of MR::MoveObjectByMouseImpl
        cancel();
        return false;
    }

    if ( initViewportId_ != viewer->getHoveredViewportId() )
        return false;

    // Workaround before release for (SI-2515) E-compass flies away.
    // Just forbid doing it with object directly.
    if ( detachControls_ )
    {
        return false;
    }

    const MR::AffineXf3f xfBefore = picked_.obj->worldXf();
    // A change from outside clears the drag, and what is left of it would move the object from an identity
    if ( !onMouseMove( x, y ) )
    {
        if ( draggingObject_ )
        {
            finishObjectDrag_();
            setupCompass();
        }
        return false;
    }
    xfChanged_ = true;

    const MR::AffineXf3f xfAfter = currentXf_ * initialXf_;
    const MR::AffineXf3f addXf = xfAfter * xfBefore.inverse();

    if ( transformMode_ == TransformMode::NonUniformScale )
    {
        auto widgetControlsXf = widget_.getControlsXf();
        MR::Matrix3f rotation, scaling;
        MR::decomposeMatrix3( widgetControlsXf.A, rotation, scaling );

        MR::Box3f bbox;
        if ( const auto visualObject = std::dynamic_pointer_cast<MR::VisualObject>( picked_.obj ) )
            bbox = visualObject->getBoundingBox();
        auto bboxSz = bbox.size();
        float maxDimBBox = std::max( bboxSz[0], std::max( bboxSz[1], bboxSz[2] ) );
        MR::Box3f bboxTr = MR::transformed( bbox, xfAfter );
        auto bboxTrSz = bboxTr.size();
        float maxDimBBoxTr = std::max( bboxTrSz[0], std::max( bboxTrSz[1], bboxTrSz[2] ) );
        float uniformScalingFromInitial = maxDimBBoxTr / maxDimBBox;

        const MR::AffineXf3f xfFixed( MR::Matrix3f::scale( uniformScalingFromInitial ) * rotation, widgetControlsXf.b );
        widget_.setControlsXf( xfFixed );
    }
    else
    {
        widget_.setControlsXf( turnedControlsXf_( currentXf_, initialWidgetXf_ ) );
    }

    processMovement_( addXf, true );
    objectMoved_ = true;

    return true;
}

bool ExperimentalCompassPlugin::onDragEnd_( MR::MouseButton btn, int modifiers )
{
    if ( !picked_ )
        return false;

    const auto res = /*MoveObjectByMouseImpl::*/ onMouseUp( btn, modifiers );
    // Nothing to release means the drag was cleared from outside, and the compass stayed where it was
    const bool clearedFromOutside = draggingObject_ && !res;
    finishObjectDrag_();
    if ( clearedFromOutside )
        setupCompass();
    return res;
}

void ExperimentalCompassPlugin::finishObjectDrag_()
{
    if ( !std::exchange( draggingObject_, false ) )
        return;
    Logs::trace( "Compass: object drag ended, object moved {}", objectMoved_ );
    endMovement_( objectMoved_ );
    objectMoved_ = false;
    shortcutSuspension_.reset();
    applyHeldKeysModes_();
}

void ExperimentalCompassPlugin::postDraw_()
{
    if ( const auto& menu = MR::getViewerInstance().getMenuPlugin() )
        /*MoveObjectByMouseImpl::*/ onDrawDialog();

    // check if picked object became unavailable for picking
    if ( picked_ )
    {
        if ( !picked_.obj->parent() )
        {
            reset();
            return;
        }

        if ( picked_.key > 0 )
        {
            if ( !registeredObjects_.contains( picked_.key ) ||
                 !registeredObjects_.at( picked_.key ).pick( picked_.obj ) )
                reset();
        }
    }
}

void ExperimentalCompassPlugin::pickObjectUnderCurrentMousePosition_()
{
    // pretend we clicked LMB
    int mods = collectModifiersStatus_();
    onMouseDown_( MR::MouseButton::Left, mods );
}

const float ExperimentalCompassPlugin::getXfStep_(
    const bool plus, const SM::ControlBit typeCompass, const ScreenMovementType typeScreenMovement,
    const Speed speed ) const
{
    if ( customGetHotKeyStepCallback_ )
        return customGetHotKeyStepCallback_( plus, picked_.obj, typeCompass, typeScreenMovement, speed );

    auto getMoveStepLambda = [this]( const Speed speed ) -> float
    {
        switch ( speed )
        {
        case Speed::fast:
            return largeMoveStep_;
        case Speed::slow:
            return smallMoveStep_;
        case Speed::regular:
            return regularMoveStep_;
        default:
            assert( false );
            return 0.f;
        }
    };

    auto getRotStepLambda = [this]( const Speed speed ) -> float
    {
        switch ( speed )
        {
        case Speed::fast:
            return largeRotStep_;
        case Speed::slow:
            return smallRotStep_;
        case Speed::regular:
            return regularRotStep_;
        default:
            assert( false );
            return 0.f;
        }
    };
    float step = 0.f;
    if ( ( typeCompass & SM::ControlBit::RotMask ) != SM::ControlBit::None )
        step = degToRad( getRotStepLambda( speed ) );
    else if ( typeScreenMovement == ScreenMovementType::Rotation )
        step = degToRad( getRotStepLambda( speed ) );
    else
        step = degToRad( getMoveStepLambda( speed ) );

    return plus ? step : -step;
}

void ExperimentalCompassPlugin::moveFor_( const MR::Vector3f& move )
{
    // A keyboard step inside a mouse move would end that move and subscribe to the xf under it
    if ( !picked_ || shortcutSuspension_ )
    {
        return;
    }

    startMovement_();

    const MR::AffineXf3f addXf = MR::AffineXf3f::translation( move );

    widget_.setControlsXf( turnedControlsXf_( addXf, widget_.getControlsXf() ) );

    processMovement_( addXf, false );

    endMovement_( true );
}

void ExperimentalCompassPlugin::rotFor_( const MR::AffineXf3f& rotXf )
{
    if ( !picked_ || shortcutSuspension_ )
    {
        return;
    }

    startMovement_();

    const MR::AffineXf3f& addXf = rotXf;

    widget_.setControlsXf( turnedControlsXf_( addXf, widget_.getControlsXf() ) );

    processMovement_( addXf, false );

    endMovement_( true );
}

void ExperimentalCompassPlugin::drawJawHints()
{
    if ( !ImGui::BeginTable( "##ExperimentalCompassJawHints", 2 ) )
        return;

    // As info panel of Segmentation: text, then key in its frame and mouse button
    const float innerSpacing = ImGui::GetStyle().ItemInnerSpacing.x;
    const auto drawHint = [innerSpacing]( const std::string& text, const std::string& key )
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex( 0 );
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "%s", text.c_str() );

        ImGui::TableSetColumnIndex( 1 );
        if ( !key.empty() )
        {
            SI::UI::hintKey( key );
            ImGui::SameLine( 0.f, innerSpacing );
            ImGui::AlignTextToFramePadding();
            ImGui::Text( "+" );
            ImGui::SameLine( 0.f, innerSpacing );
        }
        SI::UI::icon( SI::UI::cMouseLeftIcon );
    };

    // Read here, not from member: hints are drawn by dialogs that may open before compass
    const std::string rotationModifier = Utils::Strings::toLowerAnsi(
        MLHelpers::getConfig<std::string, "technical.ExperimentalCompass.rotationModifier">() );
    drawHint( s_tr( "Pick the jaw (click)" ) + ":", {} );
    drawHint( s_tr( "Move the jaw (drag)" ) + ":", {} );
    drawHint( s_tr( "Rotate the jaw (drag)" ) + ":", rotationModifier == "shift" ? "SHIFT" : "CTRL" );
    // Line below keeps step of rows: their texts stand in frame padding and between two cell paddings
    ImGui::PushStyleVar(
        ImGuiStyleVar_ItemSpacing, { ImGui::GetStyle().ItemSpacing.x, ImGui::GetStyle().CellPadding.y } );
    ImGui::EndTable();
    ImGui::PopStyleVar();

    ImGui::AlignTextToFramePadding();
    ImGui::TextWrapped( "%s", _tr( "Arrows and rings on the jaw move and rotate it too" ) );
}

//  load rotation modifier from config ("Ctrl" or "Shift"; default Ctrl)
void ExperimentalCompassPlugin::readRotationModifyer()
{
    std::string rotMod = MLHelpers::getConfig<std::string, "technical.ExperimentalCompass.rotationModifier">();
    rotMod = Utils::Strings::toLowerAnsi( rotMod );
    if ( rotMod == "shift" )
        rotationModifierMask_ = GLFW_MOD_SHIFT;
    else
        rotationModifierMask_ = GLFW_MOD_CONTROL; // fallback
}

/*MR::MoveObjectByMouseImpl::*/ ExperimentalCompassPlugin::TransformMode ExperimentalCompassPlugin::
    modeFromPickModifiers_( int modifiers ) const
{
    // reject unknown modifiers or ALT+rotation pressed together
    if ( ( modifiers & ~( GLFW_MOD_SHIFT | GLFW_MOD_CONTROL | GLFW_MOD_ALT ) ) != 0 ||
         ( ( modifiers & GLFW_MOD_ALT ) == GLFW_MOD_ALT &&
           ( modifiers & rotationModifierMask_ ) == rotationModifierMask_ ) )
    {
        return TransformMode::None;
    }

    const bool scalingAllowed = isScalingAllowed_( picked_ );
    if ( scalingAllowed && ( ( modifiers & GLFW_MOD_ALT ) == GLFW_MOD_ALT ) )
        return TransformMode::UniformScale;
    else if ( ( modifiers & rotationModifierMask_ ) == rotationModifierMask_ )
        return TransformMode::Rotation;
    else
        return TransformMode::Translation;
}

void /* MoveObjectByMouseImpl*/ ExperimentalCompassPlugin::setStartPoint_( MR::Vector3f& startPoint ) const
{
    MR::Viewer& viewerRef = MR::getViewerInstance();
    MR::Viewport& viewport = viewerRef.viewport( viewerRef.getHoveredViewportId() );
    MR::Vector2i mousePos = viewerRef.mouseController().getMousePos();
    MR::Vector3f viewportPos =
        viewerRef.screenToViewport( MR::Vector3f( float( mousePos.x ), float( mousePos.y ), 0.f ), viewport.id );
    startPoint = viewport.unprojectPixelRay( MR::Vector2f( viewportPos.x, viewportPos.y ) ).project( startPoint );
}

void /* MoveObjectByMouseImpl*/ ExperimentalCompassPlugin::onDrawDialog()
{
    const float menuScaling = MR::UI::scale();

    if ( deadZonePixelRadius_ > 0.0f )
    {
        // std::vector<std::shared_ptr<MR::VisualObject>> tempObjects;
        TransformMode expectedMode = transformMode_;

        if ( picked_ )
        {
            int mods = collectModifiersStatus_();
            expectedMode = modeFromPickModifiers_( mods );
        }

        if ( picked_ &&
             ( expectedMode == TransformMode::Rotation || expectedMode == TransformMode::UniformScale ||
               expectedMode == TransformMode::NonUniformScale ) )
        {
            // In every viewport compass ring is seen in, each clipped to its own rectangle
            auto drawList = ImGui::GetBackgroundDrawList();
            for ( const auto& vp : MR::getViewerInstance().viewport_list )
            {
                if ( !picked_.obj->globalVisibility( vp.id ) )
                    continue;
                const auto vpRect = HelpersUI::Gui2D::viewportRectangle( vp );
                drawList->PushClipRect( { vpRect.min.x, vpRect.min.y }, { vpRect.max.x, vpRect.max.y } );

                const ImVec2 screenPos = ::transformToScreenCoords( vp, xfCenterPoint_ );
                drawList->AddCircleFilled(
                    ImVec2( screenPos.x, screenPos.y ), menuScaling * deadZonePixelRadius_,
                    MR::Color::gray().scaledAlpha( 0.5f ).getUInt32() );
                if ( deadZonePixelRadius_ * 0.5f > 4.0f )
                {
                    drawList->AddCircleFilled(
                        ImVec2( screenPos.x, screenPos.y ), menuScaling * 4.0f, MR::Color::red().getUInt32() );
                }
                drawList->PopClipRect();
            }
        }
    }

    if ( !isMoving() )
        return;
    if ( transformMode_ != TransformMode::None )
    {
        auto drawList = ImGui::GetBackgroundDrawList();
        drawList->AddPolyline(
            visualizeVectors_.data(), int( visualizeVectors_.size() ),
            MR::SceneColors::get( MR::SceneColors::Labels ).getUInt32(), ImDrawFlags_None, 1.f );
    }
    if ( transformMode_ == TransformMode::Translation )
        ImGui::SetTooltip( "%s : %s", _tr( "Distance" ), MR::valueToString<MR::LengthUnit>( shift_ ).c_str() );
    if ( transformMode_ == TransformMode::Rotation )
        ImGui::SetTooltip( "%s : %s", _tr( "Angle" ), MR::valueToString<MR::AngleUnit>( angle_ ).c_str() );
    if ( transformMode_ == TransformMode::UniformScale )
        ImGui::SetTooltip( "%s : %s", _tr( "Uniform Scale" ), MR::valueToString<MR::RatioUnit>( scale_ ).c_str() );
    if ( transformMode_ == TransformMode::NonUniformScale )
        ImGui::SetTooltip( "%s : %s", _tr( "Non-Uniform Scale" ), MR::valueToString<MR::RatioUnit>( scale_ ).c_str() );
}

bool /* MoveObjectByMouseImpl*/ ExperimentalCompassPlugin::onMouseDown( MR::MouseButton button, int modifiers )
{
    if ( initViewportId_ != viewer->getHoveredViewportId() )
        return false;

    cancel();
    (void)modifiers;
    transformMode_ = pick_( button, modifiers );
    if ( transformMode_ == TransformMode::None )
    {
        clear_();
        return false;
    }

    MR::Viewport& viewport = viewer->viewport( initViewportId_ );

    currentButton_ = button;
    screenStartPoint_ = viewer->mouseController().getMousePos();

    auto viewportStartPoint = viewport.projectToViewportSpace( worldStartPoint_ );
    viewportStartPointZ_ = viewportStartPoint.z;

    MR::Vector3f viewportCenterPoint;
    if ( transformMode_ == TransformMode::Rotation || transformMode_ == TransformMode::UniformScale ||
         transformMode_ == TransformMode::NonUniformScale )
    {
        viewportCenterPoint = viewport.projectToViewportSpace( xfCenterPoint_ );

        if ( deadZonePixelRadius_ > 0.0f )
        {
            const float menuScaling = MR::UI::scale();

            float realDeadZone = deadZonePixelRadius_;
            realDeadZone *= menuScaling;

            if ( MR::to2dim( viewportStartPoint - viewportCenterPoint ).lengthSq() <= MR::sqr( realDeadZone ) )
            {
                clear_();
                return false;
            }
        }
    }

    angle_ = 0.f;
    shift_ = 0.f;
    scale_ = 1.f;
    currentXf_ = {};
    initialXf_ = {};
    connections_.clear();
    if ( picked_ )
    {
        initialXf_ = picked_.obj->worldXf();
        initialWidgetXf_ = widget_.getControlsXf();

        connections_.emplace_back( picked_.obj->worldXfChangedSignal.connect(
            [this]
            {
                if ( !changingXfFromMouseMove_ )
                    clear_(); // stop mouse dragging if the transformation was changed from outside (e.g. undo)
            } ) );
    }

    if ( transformMode_ == TransformMode::Rotation || transformMode_ == TransformMode::UniformScale ||
         transformMode_ == TransformMode::NonUniformScale )
    {
        MR::Line3f centerAxis =
            viewport.unprojectPixelRay( MR::Vector2f( viewportCenterPoint.x, viewportCenterPoint.y ) );
        referencePlane_ = MR::Plane3f::fromDirAndPt( centerAxis.d.normalized(), xfCenterPoint_ );

        MR::Line3f startAxis = viewport.unprojectPixelRay( MR::Vector2f( viewportStartPoint.x, viewportStartPoint.y ) );

        if ( auto crossPL = MR::intersection( referencePlane_, startAxis ) )
            worldStartPoint_ = *crossPL;
        else
            spdlog::warn( "Bad cross start axis and rotation plane" );

        setVisualizeVectors_( { xfCenterPoint_, worldStartPoint_, xfCenterPoint_, worldStartPoint_ } );
    }
    else // if ( transformMode_ == TransformMode::Translation )
        setVisualizeVectors_( { worldStartPoint_, worldStartPoint_ } );

    return true;
}

bool ExperimentalCompassPlugin::onMouseMove( int x, int y )
{
    if ( transformMode_ == TransformMode::None )
        return false;

    if ( initViewportId_ != viewer->getHoveredViewportId() )
        return false;

    MR::Viewport& viewport = viewer->viewport( initViewportId_ );

    if ( !xfChanged_ &&
         ( screenStartPoint_ - viewer->mouseController().getMousePos() ).lengthSq() < minDistance() * minDistance() )
        return true; // mouse has moved less than threshold to change objects' transformation

    auto viewportEnd = viewer->screenToViewport( MR::Vector3f( float( x ), float( y ), 0.f ), viewport.id );
    auto worldEndPoint = viewport.unprojectFromViewportSpace( { viewportEnd.x, viewportEnd.y, viewportStartPointZ_ } );

    if ( transformMode_ == TransformMode::Rotation )
    {
        auto endAxis = viewport.unprojectPixelRay( MR::Vector2f( viewportEnd.x, viewportEnd.y ) );
        if ( auto crossPL = intersection( referencePlane_, endAxis ) )
            worldEndPoint = *crossPL;
        else
            spdlog::warn( "Bad cross end axis and rotation plane" );

        const MR::Vector3f vectorStart = worldStartPoint_ - xfCenterPoint_;
        const MR::Vector3f vectorEnd = worldEndPoint - xfCenterPoint_;
        const float abSquare = vectorStart.length() * vectorEnd.length();
        if ( abSquare < 1.e-6 )
            angle_ = 0.f;
        else
            angle_ = angle( vectorStart, vectorEnd );

        if ( dot( referencePlane_.n, cross( vectorStart, vectorEnd ) ) > 0.f )
            angle_ = 2.f * MR::PI_F - angle_;

        // Now put to range [-pi; +pi]
        if ( angle_ > MR::PI_F )
        {
            angle_ -= 2.f * MR::PI_F;
        }
        if ( downShiftMode_ )
        {
            float downshift = MLHelpers::getConfig<float, "technical.ExperimentalCompass.downshiftRotateByObject">();
            angle_ *= downshift;
            currentXf_ = // proper "-angle_" here, because n is along user view
                MR::AffineXf3f::xfAround( MR::Matrix3f::rotation( referencePlane_.n, -angle_ ), xfCenterPoint_ );
            auto worldEndPointVector = worldStartPoint_ - xfCenterPoint_;
            worldEndPointVector = currentXf_.A * worldEndPointVector;
            auto wep = worldEndPointVector + xfCenterPoint_;
            setVisualizeVectors_( { xfCenterPoint_, worldStartPoint_, xfCenterPoint_, wep } );
        }
        else
        {
            currentXf_ = MR::AffineXf3f::xfAround( MR::Matrix3f::rotation( vectorStart, vectorEnd ), xfCenterPoint_ );
            setVisualizeVectors_( { xfCenterPoint_, worldStartPoint_, xfCenterPoint_, worldEndPoint } );
        }
    }
    else if ( transformMode_ == TransformMode::UniformScale || transformMode_ == TransformMode::NonUniformScale )
    {
        auto endAxis = viewport.unprojectPixelRay( MR::Vector2f( viewportEnd.x, viewportEnd.y ) );
        if ( auto crossPL = intersection( referencePlane_, endAxis ) )
            worldEndPoint = *crossPL;
        else
            spdlog::warn( "Bad cross end axis and rotation plane" );

        const MR::Vector3f vectorStart = worldStartPoint_ - xfCenterPoint_;
        const MR::Vector3f vectorEnd = worldEndPoint - xfCenterPoint_;
        scale_ = vectorStart.lengthSq() < 1.0e-7f
            ? 1.0f
            : std::clamp( std::sqrt( vectorEnd.lengthSq() / vectorStart.lengthSq() ), 0.01f, 100.0f );

        if ( downShiftMode_ )
        {
            float downshift = MLHelpers::getConfig<float, "technical.ExperimentalCompass.downshiftScaleByObject">();
            scale_ = downshift * ( scale_ - 1 ) + 1;
        }

        setVisualizeVectors_( { xfCenterPoint_, worldEndPoint } );

        // Scale around center point (e.g. bounding box center)
        if ( transformMode_ == TransformMode::UniformScale )
        {
            currentXf_ = MR::AffineXf3f::xfAround( MR::Matrix3f::scale( scale_ ), xfCenterPoint_ );
        }
        else // if ( transformMode_ == TransformMode::NonUniformScale )
        {
            auto rotMat = MR::Matrix3f::rotation( vectorEnd, MR::Vector3f::plusX() );
            auto scaleAlongMat = rotMat.inverse() * MR::Matrix3f::scale( scale_, 1, 1 ) * rotMat;
            currentXf_ = MR::AffineXf3f::xfAround( scaleAlongMat, xfCenterPoint_ );
        }
    }
    else // if ( transformMode_ == TransformMode::Translation )
    {
        float downshift =
            downShiftMode_ ? MLHelpers::getConfig<float, "technical.ExperimentalCompass.downshiftMoveByObject">() : 1.f;
        auto shiftVector = downshift * ( worldEndPoint - worldStartPoint_ );
        shift_ = shiftVector.length();
        setVisualizeVectors_( { worldStartPoint_, worldStartPoint_ + shiftVector } );

        currentXf_ = MR::AffineXf3f::translation( shiftVector );

        // In translation mode center is not indicated but being changed (unlike in other modes).
        // Update it because user may suddenly switch mode.
        xfCenterPoint_ = ( currentXf_ * initialXf_ )( centerPoint_ );
    }
    return true;
}

bool /* MoveObjectByMouseImpl*/ ExperimentalCompassPlugin::onMouseUp( MR::MouseButton button, int /*modifiers*/ )
{
    if ( button != currentButton_ )
        return false;

    bool res = transformMode_ != TransformMode::None;
    cancel();
    return res;
}

bool /* MoveObjectByMouseImpl*/ ExperimentalCompassPlugin::isMoving() const
{
    return transformMode_ != TransformMode::None && xfChanged_;
}

void /* MoveObjectByMouseImpl*/ ExperimentalCompassPlugin::cancel()
{
    connections_.clear();
    if ( transformMode_ == TransformMode::None )
        return;
    clear_();
}

ExperimentalCompassPlugin::TransformMode /* MoveObjectByMouseImpl*/ ExperimentalCompassPlugin::pick_(
    MR::MouseButton button, int modifiers )
{
    // Use LMB for `Translation` and Ctrl+LMB for `Rotation`
    auto mode = modeFromPick_( button, modifiers );
    if ( mode == TransformMode::None )
        return mode;

    MR::Viewer& viewerRef = MR::getViewerInstance();
    MR::Viewport& viewport = viewerRef.viewport( viewerRef.getHoveredViewportId() );
    // Pick a single object under cursor
    MR::ObjAndPick res = viewport.pickRenderObject();
    auto& [obj, pick] = res;

    // We do not change object here.
    // But do not allow move object if drag started not on object where compass resides
    if ( const auto realPickedObj = onPick_( obj ); !realPickedObj || realPickedObj != picked_ )
        return TransformMode::None;

    xfCenterPoint_ = picked_.obj->worldXf()( centerPoint_ );
    setStartPoint_( worldStartPoint_ );

    return mode;
}

ExperimentalCompassPlugin::TransformMode /* MoveObjectByMouseImpl*/ ExperimentalCompassPlugin::modeFromPick_(
    MR::MouseButton button, int modifiers ) const
{
    auto mode = modeFromPickModifiers_( modifiers );
    if ( mode == TransformMode::None )
        return mode;
    if ( mode == TransformMode::UniformScale && button == MR::MouseButton::Right )
        return TransformMode::NonUniformScale;
    if ( button == MR::MouseButton::Left )
        return mode;
    return TransformMode::None;
}

void /* MoveObjectByMouseImpl*/ ExperimentalCompassPlugin::clear_()
{
    xfChanged_ = false;
    transformMode_ = TransformMode::None;
    initialXf_ = {};
    visualizeVectors_.clear();
    currentButton_ = MR::MouseButton::NoButton;
}

void /* MoveObjectByMouseImpl*/ ExperimentalCompassPlugin::setVisualizeVectors_( std::vector<MR::Vector3f> worldPoints )
{
    MR::Viewport& viewport = viewer->viewport();
    visualizeVectors_.clear();
    for ( const auto& p : worldPoints )
    {
        visualizeVectors_.emplace_back( ::transformToScreenCoords( viewport, p ) );
    }
}

void ExperimentalCompassPlugin::drawScaleSlider_(
    const char* label, float& axisScale, const char* axisName, int axis, float minScale, float maxScale )
{
    SI::UI::slider(
        label, axisScale, minScale, maxScale, "%.2f",
        ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_NoRoundToFormat );
    const bool active = ImGui::IsItemActive();
    if ( ImGui::IsItemDeactivatedAfterEdit() )
    {
        const float targetScale = axisScale;
        const auto xf = picked_.obj->worldXf();
        const MR::Vector3f c = xf.A.col( axis );
        const float curScale = c.length();
        if ( curScale >= cMinScaleForRescale )
        {
            MR::Vector3f k = MR::Vector3f::diagonal( 1.f );
            k[axis] = targetScale / curScale;
            MR::AppendHistory<MR::ChangeXfAction>( _t( "Scale object" ), picked_.obj );
            startMovement_(); // disconnects xfChanged cascade (prevents instant revert)
            picked_.obj->setWorldXf( xf * MR::AffineXf3f::xfAround( MR::Matrix3f::scale( k ), centerPoint_ ) );
            endMovement_( true ); // fires EndModify (commits staging) + reconnects xfChanged
            setupCompass();
            Logs::info( "{} slider set to {}", axisName, targetScale );
        }
    }
    if ( !active && picked_ )
        axisScale = objectScaleAlongAxis_( *picked_.obj, axis );
}

float ExperimentalCompassPlugin::objectScaleAlongAxis_( const MR::Object& obj, int axis )
{
    return obj.worldXf().A.col( axis ).length();
}

MR_REGISTER_RIBBON_ITEM( ExperimentalCompassPlugin )
