#include "BiteJumpSetupPlugin.h"

#include "AppStatePlugin.h"
#include "DeveloperModePlugin.h"
#include "ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "MechanicalArticulator/VirtualBiteController.h"
#include "MidPlanePlugin.h"
#include "PluginsManager.h"
#include "SIUIElements.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"
#include "VirtualBitePlugin.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/Attachment.h"

#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{

BiteJumpSetupPlugin* sInstance{ nullptr };

// Slider ranges, as Mandible Shift of Segmentor
constexpr float cMaxShift = 10.f; // mm
constexpr float cMaxAngle = 20.f; // degrees

} // namespace

BiteJumpSetupPlugin::BiteJumpSetupPlugin() : PluginParent( "Bite Jump Setup" )
{
    sInstance = this;
}

BiteJumpSetupPlugin::~BiteJumpSetupPlugin()
{
    sInstance = {};
}

BiteJumpSetupPlugin* BiteJumpSetupPlugin::instance()
{
    return sInstance;
}

struct BiteJumpSetupPluginDialogStyle : public BaseDialogStyle
{
    BiteJumpSetupPluginDialogStyle()
    {
        infoTooltipText_ =
            _t( "<b>What:</b><br><tab>Virtually close the jaws into bite.<br><b>How:</b><br>"
                "<tab>1. Choose on which stages the jump is applied in <b>Mode</b>.<br>"
                "<tab>2. Click <b>Compute</b>.<br>"
                "<tab>3. Show or hide the jump with <b>Virtual Bite Jump</b>, the dialog may be closed.<br>" );
    }
};

void BiteJumpSetupPlugin::createDialogStyle_()
{
    style_ = std::make_unique<BiteJumpSetupPluginDialogStyle>();
}

std::shared_ptr<BiteJumpSetupPluginDialogStyle> BiteJumpSetupPlugin::style()
{
    return std::dynamic_pointer_cast<BiteJumpSetupPluginDialogStyle>( style_ );
}

bool BiteJumpSetupPlugin::onSmilePluginEnable_()
{
    jawPair_ = DataModel::getActiveJawPair();
    ActiveJaw::set( jawPair_->getVirtualBiteMovingJaw() );
    // Bite is judged against the mid plane, as in Articulation
    if ( const auto midPlane = MidPlanePlugin::instance(); midPlane && !midPlane->isActive() )
        midPlaneEnabledHere_ = PluginsManager::activatePlugin( midPlane );
    setupCompass_();
    return true;
}

bool BiteJumpSetupPlugin::onSmilePluginDisable_()
{
    // Closing the dialog leaves the jump as it is shown
    resetCompass_();
    if ( const auto midPlane = MidPlanePlugin::instance(); midPlane && midPlaneEnabledHere_ )
        midPlane->enable( false );
    midPlaneEnabledHere_ = false;
    jawPair_.reset();
    pendingMode_.reset();
    dragAction_.reset();
    return true;
}

void BiteJumpSetupPlugin::clearHistoryOnDisable_()
{
    VirtualBiteChanged::filterHistory();
}

void BiteJumpSetupPlugin::viewportOnEnable_()
{
    if ( const auto it = MR::RibbonSchemaHolder::schema().items.find( "Quad Viewports" );
         it != MR::RibbonSchemaHolder::schema().items.end() )
        it->second.item->action();
}

void BiteJumpSetupPlugin::viewportOnDisable_()
{
    setupSingleViewport_();
}

void BiteJumpSetupPlugin::preSetupView_()
{
    // Same views as Articulation: the bite is judged from the side, from above and from below
    if ( viewer->viewport_list.size() != 4 )
        return;

    const auto lookAlong = []( MR::Viewport& viewport, const auto& view )
    {
        viewport.cameraLookAlong( view.dir, view.up );
    };
    lookAlong( viewer->viewport_list[0], CameraUtils::CameraDirection::getRightView() );
    lookAlong( viewer->viewport_list[2], CameraUtils::CameraDirection::getTopView() );
    lookAlong( viewer->viewport_list[3], CameraUtils::CameraDirection::getBottomView() );
}

void BiteJumpSetupPlugin::preDraw_()
{
    if ( compassTooltip_.empty() )
        return;
    // As StagingPlugin tells why compass does not take a tooth
    HelpersUI::WithStyle styleGuard( "InfoTooltip" );
    ImGui::SetNextWindowPos( ImGui::GetMousePos(), ImGuiCond_Always );
    ImGui::BeginTooltip();
    ImGuiHelpers::drawPseudoHTMLText( compassTooltip_.c_str(), 400.f );
    ImGui::EndTooltip();
}

bool BiteJumpSetupPlugin::onMouseMove_( int, int )
{
    compassTooltip_.clear();
    return false;
}

ActiveJaw::Usage BiteJumpSetupPlugin::jawUsage_() const
{
    // The moving jaw is a debugging choice: there the switcher picks it
    return DeveloperModePlugin::isDeveloperModeEnabled() ? ActiveJaw::Usage::Single : ActiveJaw::Usage::Fixed;
}

std::optional<JawType> BiteJumpSetupPlugin::jawPreferred_() const
{
    if ( jawPair_ )
        return jawPair_->getVirtualBiteMovingJaw();
    return {};
}

DataModel::VirtualBiteMode BiteJumpSetupPlugin::shownMode_() const
{
    if ( VirtualBiteController::instance().isVirtualBiteComputed() || !pendingMode_ )
        return DataModel::getVirtualBiteMode( jawPair_ );
    return *pendingMode_;
}

void BiteJumpSetupPlugin::drawModeCombo_( const bool computed )
{
    auto& controller = VirtualBiteController::instance();
    const auto mode = shownMode_();

    // Order of the combo, not of the enum
    constexpr std::array cModes{
        DataModel::VirtualBiteMode::FinalStep, DataModel::VirtualBiteMode::AfterFinal,
        DataModel::VirtualBiteMode::PerStage, DataModel::VirtualBiteMode::PerStageWithoutFinal };
    const std::vector<std::string> names{
        s_tr( "Final stage only" ), s_tr( "After final stage" ), s_tr( "Every stage" ),
        s_tr( "Every stage but final" ) };
    const std::vector<std::string> tooltips{
        s_tr( "Bite jump only on final stage" ), s_tr( "Bite jump as an extra step after final stage" ),
        s_tr( "Bite jump on every stage after initial" ),
        s_tr( "Bite jump on every stage after initial, final stays without it" ) };

    int modeIndex = int( std::find( cModes.begin(), cModes.end(), mode ) - cModes.begin() );
    if ( !SI::UI::combo( _tr( "Mode" ), &modeIndex, names, true, tooltips ) )
        return;

    const auto newMode = cModes[modeIndex];
    if ( !computed )
    {
        pendingMode_ = newMode;
        return;
    }
    SET_BUSY_BLOCK;
    MR::AppendHistory<VirtualBiteChanged>( _t( "Change bite jump mode" ), jawPair_ );
    controller.setVirtualBiteMode( newMode );
}

std::string BiteJumpSetupPlugin::editDisableReason_() const
{
    const int stage = DataModel::getActiveStageIndex();
    if ( !VirtualBiteController::instance().isVirtualBiteOn() )
        return s_tr( "Turn on Virtual Bite Jump to edit it" );
    if ( stage == 0 )
        return s_tr( "Initial stage has no bite jump" );
    const bool finalStage = stage == DataModel::StageController::instance().getFinal().index;
    const auto mode = shownMode_();
    if ( mode == DataModel::VirtualBiteMode::FinalStep && !finalStage )
        return s_tr( "In Final stage only mode the jump is edited on the final stage" );
    if ( mode == DataModel::VirtualBiteMode::AfterFinal && !VirtualBiteController::instance().isOnBiteJumpStage() )
        return s_tr( "In After final stage mode the jump is edited on the bite jump stage" );
    if ( mode == DataModel::VirtualBiteMode::PerStageWithoutFinal && finalStage )
        return s_tr( "In Every stage but final mode the final stage has no bite jump" );
    return {};
}

void BiteJumpSetupPlugin::setupCompass_()
{
    compassPlugin_ = ExperimentalCompassPlugin::instance();
    if ( !compassPlugin_ )
        return;

    // Placed in basis of moving jaw, so it follows the jump
    const auto controlsXf = [this]( const DataModel::Jaw& jaw )
    {
        const JawType jawType = jaw.getJawType();
        const MR::AffineXf3f& worldXf = jaw.worldXf();
        return XfUtils::worldToBasis(
            -worldXf.linearOnly( DataModel::getJawFacialDirectionLocal( jawPair_, jawType ) ),
            worldXf.linearOnly( DataModel::getJawOcclusalDirectionLocal( jawPair_, jawType ) ),
            worldXf( DataModel::getJawOriginLocal( jawPair_, jawType ) ) );
    };

    ExperimentalCompassPlugin::SetupObject object;
    object.pick = [this]( const std::shared_ptr<MR::Object>& obj )
    {
        // Gets jaw itself: picked mesh is turned into it by getRealPickedObject
        const auto jaw = std::dynamic_pointer_cast<DataModel::Jaw>( obj );
        if ( !jaw || jaw->getJawType() != jawPair_->getVirtualBiteMovingJaw() )
            return false;
        compassTooltip_ = editDisableReason_();
        return compassTooltip_.empty();
    };
    object.getRealPickedObject = []( const std::shared_ptr<MR::VisualObject>& obj ) -> std::shared_ptr<MR::Object>
    {
        // Attachments are left to their plugin, teeth and pontics too where teeth are edited
        const bool teethEdited = AppState::isTeethEditingActive();
        for ( const MR::Object* node = obj.get(); node; node = node->parent() )
        {
            if ( dynamic_cast<const DataModel::Attachment*>( node ) ||
                 ( teethEdited && dynamic_cast<const DataModel::Tooth*>( node ) ) )
                return {};
        }
        return DataModel::getJawFromChild( obj );
    };
    object.setupCompassCallback = [controlsXf]( std::shared_ptr<MR::Object> obj, MR::Box3f& box, MR::AffineXf3f& xf )
    {
        const auto jaw = std::dynamic_pointer_cast<DataModel::Jaw>( obj );
        if ( !jaw )
            return;
        if ( const auto jawScan = jaw->find<DataModel::JawScan>() )
        {
            // Sized as in Articulation, around the controls
            const MR::Vector3f size = jawScan->getWorldBox().size() * 0.75f;
            box.min = -size / 2.f;
            box.max = box.min + size;
        }
        xf = controlsXf( *jaw );
    };
    object.setupCompassScalingAllowedCallback = []( std::shared_ptr<MR::Object> )
    {
        return false;
    };
    object.historyEnabled = false;
    registeredCompassObject_ = compassPlugin_->registerObject( object );

    compassConnection_ = compassPlugin_->signal.connect(
        [this, controlsXf]( const CompassEvent& event )
        {
            const auto data = (const CompassEventData*)event.data();
            if ( !data || !data->picked || data->picked.key != registeredCompassObject_ )
                return;
            const auto jaw = std::dynamic_pointer_cast<DataModel::Jaw>( data->picked.obj );
            if ( !jaw )
                return;

            if ( event.type() == CompassEvent::Type::StartModify )
            {
                dragAction_ = std::make_shared<VirtualBiteChanged>( _t( "Move bite jump" ), jawPair_ );
            }
            else if ( event.type() == CompassEvent::Type::ProcessModify )
            {
                // Jaw stands as jump * articulation in pair frame, so jump is what compass made of it
                DataModel::setMovingJawVirtualBiteXf(
                    jawPair_, DataModel::getActiveStageIndex(), jaw->xf() * jaw->getArticulation().inverse() );
            }
            else if ( event.type() == CompassEvent::Type::EndModify )
            {
                compassPlugin_->setControlsXf( controlsXf( *jaw ) );
                if ( dragAction_ )
                    MR::AppendHistory( std::move( dragAction_ ) );
            }
        } );

    PluginsManager::activatePlugin( compassPlugin_ );
}

void BiteJumpSetupPlugin::resetCompass_()
{
    if ( !compassPlugin_ )
        return;

    compassConnection_.disconnect();
    compassPlugin_->unregisterObject( registeredCompassObject_ );
    registeredCompassObject_ = -1;
    if ( !compassPlugin_->isAvailable() )
        compassPlugin_->enable( false );
    compassPlugin_ = nullptr;
}

void BiteJumpSetupPlugin::drawMovementSliders_()
{
    auto& controller = VirtualBiteController::instance();
    const int stage = DataModel::getActiveStageIndex();

    const std::string disableReason = editDisableReason_();

    auto values = DataModel::getVirtualBiteValues( jawPair_, stage );
    bool changed = false;
    // One history action per drag: jump is taken as it starts, appended when it ends with edit
    const auto recordDrag = [this]()
    {
        if ( ImGui::IsItemActivated() )
            dragAction_ = std::make_shared<VirtualBiteChanged>( _t( "Move bite jump" ), jawPair_ );
        if ( ImGui::IsItemDeactivatedAfterEdit() && dragAction_ )
            MR::AppendHistory( std::move( dragAction_ ) );
        else if ( ImGui::IsItemDeactivated() )
            dragAction_.reset();
    };
    const auto drawShift = [&]( const std::string& axis, LengthType& value, const std::string& tooltip )
    {
        const auto hoverability = ImGuiHelpers::setItemHoverabilityAndEnablement( tooltip, disableReason );
        const std::string label = axis + "##VirtualBiteShift";
        changed = SI::UI::slider( label.c_str(), value.value, -cMaxShift, cMaxShift, "%.2f mm" ) || changed;
        recordDrag();
    };
    const auto drawAngle = [&]( const std::string& axis, AngleType& value, const std::string& tooltip )
    {
        const auto hoverability = ImGuiHelpers::setItemHoverabilityAndEnablement( tooltip, disableReason );
        const std::string label = axis + "##VirtualBiteRotate";
        float degrees = value.degrees();
        if ( SI::UI::slider( label.c_str(), degrees, -cMaxAngle, cMaxAngle, "%.1f°" ) )
        {
            value = degToRad( degrees );
            changed = true;
        }
        recordDrag();
    };

    // Axes of global basis from config; lateral is the third, across facial and occlusal
    const std::string lateral = s_tr( "Lateral" );
    const std::string facial = s_tr( "Facial" );
    const std::string occlusal = s_tr( "Occlusal" );

    SI::UI::sectionHeader( s_tr( "Jaw movement" ) );
    drawShift( lateral, values.mesial, s_tr( "Shift the jaw left or right, along the lateral axis." ) );
    drawShift( facial, values.buccal, s_tr( "Shift the jaw forward or backward, along the facial axis." ) );
    drawShift( occlusal, values.occlusal, s_tr( "Shift the jaw up or down, along the occlusal axis." ) );

    SI::UI::sectionHeader( s_tr( "Jaw rotation" ) );
    drawAngle( lateral, values.inclination, s_tr( "Rotate the jaw around the lateral axis." ) );
    drawAngle( facial, values.angulation, s_tr( "Rotate the jaw around the facial axis." ) );
    drawAngle( occlusal, values.rotation, s_tr( "Rotate the jaw around the occlusal axis." ) );

    if ( !changed )
        return;
    DataModel::setVirtualBiteValues( jawPair_, stage, values );
    // Jaws take edited jump
    controller.setVirtualBiteOn( true );
}

void BiteJumpSetupPlugin::drawDialogContent_( ImGuiContext* )
{
    auto& controller = VirtualBiteController::instance();
    const bool computed = controller.isVirtualBiteComputed();

    drawActiveJawHeader_( s_tr( "The jaw the bite jump moves." ) );

    // Switcher is free in developer mode only, see jawUsage_; its jaw becomes moving one
    if ( const JawType chosenJaw = ActiveJaw::jaw(); DeveloperModePlugin::isDeveloperModeEnabled() &&
         chosenJaw != JawType::Unknown && chosenJaw != jawPair_->getVirtualBiteMovingJaw() )
    {
        const bool wasOn = controller.isVirtualBiteOn();
        if ( wasOn )
            controller.setVirtualBiteOn( false );
        jawPair_->setVirtualBiteMovingJaw( chosenJaw );
        if ( wasOn )
            controller.setVirtualBiteOn( true );
    }

    drawModeCombo_( computed );
    drawMovementSliders_();

    // Actions row as in Articulation: plain line, columns as wide as their captions
    SI::UI::separator( /*compact=*/true );

    const auto computeLabel = s_tr( "Compute" ) + "##VirtualBitePlugin";
    const auto resetLabel = s_tr( "Reset" ) + "##VirtualBitePlugin";
    HelpersUI::WithStyle actionsStyle( SI::UI::cDialogActionsRowStyle );
    const auto columnWidths = ImGuiHelpers::calcButtonColumnWidths( { computeLabel, resetLabel } );
    const bool actionsTable =
        ImGui::BeginTable( "##VirtualBiteActions", 2, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX );
    if ( actionsTable )
    {
        ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, columnWidths[0] );
        ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, columnWidths[1] );
        ImGui::TableNextColumn();
    }

    const std::string computeTooltip = computed && DataModel::isVirtualBiteStagesStale( jawPair_ )
        ? s_tr( "Staging changed: intermediate stages have no jump until it is computed again." )
        : s_tr( "(Re-)compute virtually calculated bite" );
    if ( SI::UI::button(
             SI::UI::ButtonType::Main, computeLabel.c_str(),
             { ImGui::GetContentRegionAvail().x, style_->buttonHeight() }, computeTooltip.c_str() ) )
    {
        SET_BUSY_BLOCK;
        MR::AppendHistory<VirtualBiteChanged>( _t( "Compute bite jump" ), jawPair_ );
        controller.calcVirtualBite( computed ? std::nullopt : pendingMode_ );
        pendingMode_.reset();
        // Computing clears the jump and hides it on the way, so the switch is turned back on here;
        // activatePlugin would not do, it answers nothing to a plugin that is already active
        controller.showVirtualBite( true );
    }

    if ( actionsTable )
        ImGui::TableNextColumn();

    const std::string resetDisableReason = computed ? "" : s_tr( "There is no Virtual Bite" );
    if ( SI::UI::button(
             SI::UI::ButtonType::Destructive, resetLabel.c_str(),
             { ImGui::GetContentRegionAvail().x, style_->buttonHeight() }, _tr( "Reset virtually calculated bite" ),
             resetDisableReason.c_str() ) )
    {
        // Identity jump in present mode, to be set by hand; shown as it was
        MR::AppendHistory<VirtualBiteChanged>( _t( "Reset bite jump" ), jawPair_ );
        controller.initVirtualBite( shownMode_() );
        controller.setVirtualBiteOn( controller.isVirtualBiteOn() );
    }

    if ( actionsTable )
        ImGui::EndTable();

    // Last control, as in Segmentation
    drawInfoPanel_( ImGui::GetCurrentContext() );
}

void BiteJumpSetupPlugin::drawInfoPanelContent_( ImGuiContext* ) const
{
    // Compass on moving jaw has no dialog of its own here
    ExperimentalCompassPlugin::drawJawHints();
}

std::string BiteJumpSetupPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();

    if ( const auto checkJawPairsExist = DataModel::checkJawPairsExists(); !checkJawPairsExist )
        return checkJawPairsExist.error();

    const auto& jawPair = DataModel::getActiveJawPair();

    if ( jawPair->getCaseType() == Utils::CaseType::Retainer || jawPair->getCaseType() == Utils::CaseType::Veneer )
        return "Not available for current case type";

    if ( const auto checkUpperJawExists = DataModel::checkJawExists( jawPair, JawType::Upper ); !checkUpperJawExists )
        return checkUpperJawExists.error();
    if ( const auto checkLowerJawExists = DataModel::checkJawExists( jawPair, JawType::Lower ); !checkLowerJawExists )
        return checkLowerJawExists.error();
    if ( const auto checkTeethExist = DataModel::checkBothJawsTeethExist( jawPair ); !checkTeethExist )
        return checkTeethExist.error();

    return "";
}

// The viewers show the jump but do not tune it: there is no setup button in their panel
#ifndef VIEWER_ONLY
MR_REGISTER_RIBBON_ITEM( BiteJumpSetupPlugin )
#endif

BiteJumpWidget::BiteJumpWidget( const ButtonsWidgetParams& params, const IButtonsWidget* parent )
  : ChildSegmentedButtonsWidget( "Bite Jump Tools", params, parent )
{}

void BiteJumpWidget::init( MR::Viewer* viewer_ )
{
    if ( const auto it = MR::RibbonSchemaHolder::schema().items.find( "Bite Jump Setup" );
         it != MR::RibbonSchemaHolder::schema().items.end() )
        addButton( { { 1, 0 }, it->second } );
    ChildSegmentedButtonsWidget::init( viewer_ );
}

void BiteJumpWidget::draw()
{
    // Setup stands beside the switch while the jump is shown: there is nothing to tune in a hidden one
    const auto switchItem = VirtualBitePlugin::instance();
    if ( switchItem && switchItem->isActive() )
        ChildSegmentedButtonsWidget::draw();
}
