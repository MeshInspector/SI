#include "CompassPlugin.h"

#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "DataModelUtils/CopyMotionToAnotherTooth.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "MRMesh/MRChangeXfAction.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRColorTheme.h"
#include "MRViewer/MRRibbonButtonDrawer.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonSchema.h"

#include <GLFW/glfw3.h>

namespace
{

CompassPlugin* sInstance{ nullptr };

constexpr const char* cChangeConrolXfActionName = "Change control xf";
constexpr const char* cChangeObjectXfActionName = _t( "Transform" );
constexpr float cMaxTranslationMultiplier = 0xC00;

} // namespace

struct CompassPluginStyle : BaseDialogStyle
{
    CompassPluginStyle()
    {
        dialogWidth_ = MLHelpers::getConfig<float, "technical.CompassPlugin.DialogStyle.dialogWidth">();
        controlWidth_ = MLHelpers::getConfig<float, "technical.CompassPlugin.DialogStyle.controlWidth">();
    }
    float controlWidth() { return scaleScreenPoint( controlWidth_ ); }
protected:
    float controlWidth_;
};

CompassPlugin::CompassPlugin() : PluginParent( "Compass plugin" )
{
    sInstance = this;
    setAvailableCallbackDefault();
}

CompassPlugin::~CompassPlugin()
{
    sInstance = nullptr;
}

CompassPlugin* CompassPlugin::instance()
{
    return sInstance;
}

std::string CompassPlugin::disableReason_() const
{
    std::string disableReason;
    if ( availableCallback_ )
        disableReason = availableCallback_();

    return disableReason;
}

void CompassPlugin::createDialogStyle_()
{
    style_ = std::make_unique<CompassPluginStyle>();
}

std::shared_ptr<CompassPluginStyle> CompassPlugin::style() const
{
    return std::dynamic_pointer_cast<CompassPluginStyle>( style_ );
}

bool CompassPlugin::onSmilePluginEnable_()
{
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
            else // type == MR::HistoryStore::ChangeType::PostRedo
            {
                if ( store.getLastActionName( MR::HistoryAction::Type::Undo ) == cChangeObjectXfActionName )
                    focusOnObject_();
            }
        } );

    return true;
}

bool CompassPlugin::onSmilePluginDisable_()
{
    reset_();
    MR::FilterHistoryByCondition(
        []( const std::shared_ptr<MR::HistoryAction>& action ) { return action->name() == cChangeConrolXfActionName; },
        true );
    historyConnection_.disconnect();

    return true;
}

void CompassPlugin::drawDialogContent_( ImGuiContext* )
{
    const float menuScaling = MR::UI::scale();

    const std::string scaleText =
        fmt::format( f_tr( "Click {} + LMB and drag along axis to scale" ), PlatformUI::getAltButtonName() );
    ImGui::Text( "%s", scaleText.c_str() );

    ImGui::Text( "%s", _tr( "Click SPACE + LMB to copy motion on symmetrical tooth" ) );
    if ( obj_ && DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        auto controls = widget_.getControlsAs<MR::TransformControls>();

        float controlWidth = controls->getWidth();
        float radius = controls->getVisualParams().radius;
        ImGui::SetNextItemWidth( style()->controlWidth() );
        if ( MR::UI::drag<MR::LengthUnit>(
                 _tr( "Controls width" ), controlWidth, controlWidth * 1e-2f, controlWidth * 1e-3f, radius * 0.1f ) )
            controls->setWidth( controlWidth );

        ImGui::PushStyleVar(
            ImGuiStyleVar_FramePadding, { MR::cCheckboxPadding * menuScaling, MR::cCheckboxPadding * menuScaling } );
        SI::UI::checkbox( _tr( "Detach controls" ), &detachControls_ );
        ImGui::PopStyleVar();

        ImGui::PushStyleVar(
            ImGuiStyleVar_FramePadding, { MR::cCheckboxPadding * menuScaling, MR::cCheckboxPadding * menuScaling } );
        if ( SI::UI::checkbox( _tr( "Fit on mouse up" ), &fitOnMouseUp_ ) )
        {
            if ( fitOnMouseUp_ )
                focusOnObject_();
        }
        ImGui::PopStyleVar();

        const auto modeHeaderId = s_tr( "Mode" ) + "##CompassPlugin";
        if ( SI::UI::collapsingHeader( modeHeaderId.c_str(), ImGuiTreeNodeFlags_DefaultOpen ) )
        {
            MR::ControlBit newMask{};
            const std::string xyzStr = "XYZ";

            if ( ImGui::BeginTable( "Checkboxes", 3 ) )
            {
                for ( int i = 0; i < 3; ++i )
                {
                    MR::ControlBit bit = MR::ControlBit( int( MR::ControlBit::RotX ) << i );
                    bool on = bool( widget_.getTransformModeMask() & bit );
                    ImGui::TableNextColumn();
                    SI::UI::checkbox( ( s_tr( "Rot" ) + " " + xyzStr.substr( i, 1 ) ).c_str(), &on );
                    if ( on )
                        newMask |= bit;
                }

                for ( int i = 0; i < 3; ++i )
                {
                    MR::ControlBit bit = MR::ControlBit( int( MR::ControlBit::MoveX ) << i );
                    bool on = bool( widget_.getTransformModeMask() & bit );
                    ImGui::TableNextColumn();
                    SI::UI::checkbox( ( s_tr( "Move" ) + " " + xyzStr.substr( i, 1 ) ).c_str(), &on );
                    if ( on )
                        newMask |= bit;
                }

                ImGui::EndTable();
            }

            ImGui::SetNextItemWidth( style()->controlWidth() );
            if ( MR::UI::drag<MR::RatioUnit>( _tr( "Dot threshold" ), threshold_, 0.001f, 0.0f, 1.0f ) )
            {
                widget_.getControls()->setTransformModesValidator(
                    MR::TransformControls::ThresholdDotValidator( threshold_ ) );
            }
            updateTransformMode( newMask );
        }
    }
}

bool CompassPlugin::onMouseDown_( MR::MouseButton btn, int modifiers )
{
    if ( btn != MR::Viewer::MouseButton::Left )
        return false;

    MR::Viewport& viewport = MR::getViewerInstance().viewport();

    auto [obj, pick] = viewport.pick_render_object();
    if ( !obj || !onPick_( obj, pick, modifiers ) || obj_ == obj )
        return false;

    setupCompass_( obj );

    // return false to process event with transform widget
    return false;
}

bool CompassPlugin::onKeyDown_( int key, int modifier )
{
    switch ( key )
    {
    case GLFW_KEY_LEFT_ALT:
    case GLFW_KEY_RIGHT_ALT:
        widget_.setAxisTransformMode(
            ( modifier & GLFW_MOD_SHIFT ) ? MR::ObjectTransformWidget::UniformScaling
                                          : MR::ObjectTransformWidget::AxisScaling );
        break;
    case GLFW_KEY_LEFT_SHIFT:
    case GLFW_KEY_RIGHT_SHIFT:
        widget_.setAxisTransformMode(
            ( modifier & GLFW_MOD_ALT ) ? MR::ObjectTransformWidget::UniformScaling
                                        : MR::ObjectTransformWidget::AxisTranslation );
        break;

    case GLFW_KEY_SPACE:
        isSymmetricalMode_ = true;
        break;
    }
    return false;
}

bool CompassPlugin::onKeyUp_( int key, int modifier )
{
    switch ( key )
    {
    case GLFW_KEY_LEFT_ALT:
    case GLFW_KEY_RIGHT_ALT:
        widget_.setAxisTransformMode( MR::ObjectTransformWidget::AxisTranslation );
        break;
    case GLFW_KEY_LEFT_SHIFT:
    case GLFW_KEY_RIGHT_SHIFT:
        widget_.setAxisTransformMode(
            ( modifier & GLFW_MOD_CONTROL ) ? MR::ObjectTransformWidget::AxisScaling
                                            : MR::ObjectTransformWidget::AxisTranslation );
        break;

    case GLFW_KEY_SPACE:
        isSymmetricalMode_ = false;
        break;
    }
    return false;
}

std::function<std::string()> CompassPlugin::getDefaultAvailableCallback() const
{
    return []()
    {
        if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
            return checkCaseOpened.error();
        if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
            return checkCaseEditable.error();
        if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair() );
             !checkTeethExists )
            return checkTeethExists.error();

        if ( auto& activeJawPair = DataModel::getActiveJawPair();
             activeJawPair != nullptr && activeJawPair->isRevisionLocked() )
        {
            return s_tr( "Treatment plan is locked. Unlock it first to edit teeth positions." );
        }

        if ( DataModel::StageController::instance().isInitialActive() )
            return s_tr( "Editing tooth transform in Initial stage is not allowed." );

        return std::string{};
    };
}

void CompassPlugin::setAvailableCallbackDefault()
{
    setAvailableCallback( getDefaultAvailableCallback() );
}

void CompassPlugin::pickObject( std::shared_ptr<MR::VisualObject> obj )
{
    MR::PointOnObject voidPoint;
    if ( obj && obj_ != obj && onPick_( obj, voidPoint, 0 ) )
    {
        setupCompass_( obj );
    }
}

void CompassPlugin::setControlThresholdDot( float thresholdDot )
{
    widget_.getControls()->setTransformModesValidator(
        MR::TransformControls::ThresholdDotValidator( std::clamp( thresholdDot, 0.0f, 1.0f ) ) );
}

void CompassPlugin::setObjectXf( const MR::AffineXf3f& xf )
{
    auto obj = widget_.getRootObject();
    if ( !obj )
        return;
    AppendHistory<MR::ObjectTransformWidget::ChangeXfAction>( cChangeConrolXfActionName, widget_ );
    widget_.setControlsXf( xf );
}

MR::AffineXf3f CompassPlugin::getObjectXf() const
{
    auto obj = widget_.getRootObject();
    if ( !obj )
        return {};
    return obj->xf();
}

MR::AffineXf3f CompassPlugin::getCompassBasis() const
{
    if ( !obj_ )
        return {};

    return obj_->worldXf().inverse() * widget_.getControlsXf();
}

void CompassPlugin::setTranslateTooltipCallback( std::function<void( float )> callback )
{
    widget_.setTranslateTooltipCallback( callback );
}

void CompassPlugin::setRotateTooltipCallback( std::function<void( float )> callback )
{
    widget_.setRotateTooltipCallback( callback );
}

void CompassPlugin::updateTransformMode( MR::ControlBit mask )
{
    widget_.setTransformMode( mask );
}

void CompassPlugin::focusOnObject_()
{
    MR::getViewerInstance().preciseFitDataViewport(
        MR::ViewportMask::all(), MR::FitDataParams( 0.5f, false, MR::FitMode::CustomObjectsList, { obj_ } ) );
}

bool CompassPlugin::onPick_( std::shared_ptr<MR::VisualObject>& obj, MR::PointOnObject&, int )
{
    if ( pickObjectCallback_ )
        return pickObjectCallback_( obj );
    return false;
}

std::shared_ptr<DataModel::Tooth> getSymmetricalTooth( const std::shared_ptr<MR::Object>& obj )
{
    const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( obj );
    if ( !tooth )
        return nullptr;

    return DataModel::getSymmetricalTooth( tooth );
}

void CompassPlugin::setupCompass_( std::shared_ptr<MR::VisualObject> obj )
{
    reset_();
    obj_ = obj;

    threshold_ = 0.0f;
    auto objXf = obj_->worldXf();
    auto bbox = obj_->getBoundingBox();

    if ( setupCompassCallback_ )
        setupCompassCallback_( obj_, bbox, objXf );

    connectChangeXfSignal_();

    Logs::trace(
        "Create XF control with basis {}", MLHelpers::JsonReflection::serializeObject( objXf ).toStyledString() );
    widget_.create( bbox, objXf );
    widget_.getControls()->setPickThrough( true );
    widget_.followObjVisibility( obj_ );
    widget_.setStartModifyCallback(
        [&]()
        {
            // turn off prcess change objects xf signal during moving
            disconnectChangeXfSignal_();
            if ( historyEnabled_ )
            {
                moveWidgetAction_ =
                    std::make_shared<MR::ObjectTransformWidget::ChangeXfAction>( cChangeConrolXfActionName, widget_ );
                moveObjectAction_ = std::make_shared<MR::ChangeXfAction>( "Transform object", obj_ );
                if ( ( isSymmetricalMode_ ) && ( getSymmetricalTooth( obj_ ) != nullptr ) )
                    anotherObjectAction_ =
                        std::make_shared<MR::ChangeXfAction>( "Transform object", getSymmetricalTooth( obj_ ) );
            }
            if ( customStartModifyCallback_ )
                customStartModifyCallback_( obj_, moveWidgetAction_ );
        } );
    widget_.setApproveXfCallback(
        [&]( const MR::AffineXf3f& addXf )
        {
            if ( !detachControls_ )
            {
                const auto globalXf = addXf * obj_->worldXf();
                const auto xfLocalNew = obj_->parent() ? obj_->parent()->worldXf().inverse() * globalXf : globalXf;
                auto wbsize = transformed( obj_->getBoundingBox(), globalXf ).size();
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
            if ( historyEnabled_ )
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
                if ( isSymmetricalMode_ )
                {
                    if ( auto symmetricalTooth = getSymmetricalTooth( obj_ ) )
                        DataModelUtils::copyMotionToAnotherObject( obj_, symmetricalTooth, addXf );
                }
                obj_->setWorldXf( addXf * obj_->worldXf() );
            }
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
            if ( fitOnMouseUp_ )
                focusOnObject_();

            if ( customStopModifyCallback_ )
                customStopModifyCallback_( obj_ );

            connectChangeXfSignal_();
        } );
}

void CompassPlugin::reset_()
{
    moveWidgetAction_.reset();
    moveObjectAction_.reset();
    disconnectChangeXfSignal_();
    // A held handle ends its move inside, and the stop callback needs obj_ and subscribes to it again
    widget_.reset();
    disconnectChangeXfSignal_();
    obj_.reset();
}

void CompassPlugin::connectChangeXfSignal_()
{
    if ( !obj_ )
        return;
    xfChangedConnection_ = obj_->worldXfChangedSignal.connect(
        [this]()
        {
            if ( obj_ )
                setupCompass_( obj_ );
        } );
}

void CompassPlugin::disconnectChangeXfSignal_()
{
    xfChangedConnection_.disconnect();
}

MR_REGISTER_RIBBON_ITEM( CompassPlugin )
