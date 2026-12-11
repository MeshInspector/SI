#include "OcclusalFacialSetupPlugin.h"

#include "OcclusalFacialSetupWidget.h"

#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/MidPlanePlugin.h"
#include "SmileInspectorCommonPlugins/RibbonUtils.h"
#include "SmileInspectorCommonPlugins/SharedTextures.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"

#include "DataModelUtils/i18n.h"
#include "DataModelUtils/Workflow/WorkflowStepOcclusalFacial.h"

#include "Geometry/OcclusalDirectionDetector.h"

#include "MRCommonPlugins/ViewerButtons/MRSceneControlMenuItems.h"

#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRRibbonMenu.h"

namespace
{

OcclusalFacialSetupPlugin* sInstance{ nullptr };
const std::string OCCLUSAL_FACIAL_SETUP_PLUGIN_NAME = "Occlusal Facial";

// The step this dialog drives; Workflow::registerDefaultSteps makes it, so it stands there from startup
Workflow::OcclusalFacial::Step* sOcclusalFacialStep()
{
    return dynamic_cast<Workflow::OcclusalFacial::Step*>( Workflow::getStep( WorkflowType::OcclusalFacialSetup ) );
}

} // namespace

struct OcclusalFacialDialogStyle : public BaseDialogStyle
{
    OcclusalFacialDialogStyle()
    {
        infoTooltipText_ =
            _t( "<b>What:</b><br><tab>Set model orientation.<br><b>How:</b><br>"
                "<tab>1. Place 3 occlusal points and 1 facial point manually.<br>"
                "<tab>2. Rotate the camera to face the green arrow.<br>" );
    }
};

OcclusalFacialSetupPlugin::OcclusalFacialSetupPlugin()
  : SmileBasePlugin(
        OCCLUSAL_FACIAL_SETUP_PLUGIN_NAME, WorkflowType::OcclusalFacialSetup, MR::StatePluginTabs::Other,
        "workflow_facial_occlusal_setup" )
{
    sInstance = this;
}

OcclusalFacialSetupPlugin::~OcclusalFacialSetupPlugin()
{
    sInstance = nullptr;
}

OcclusalFacialSetupPlugin* OcclusalFacialSetupPlugin::instance()
{
    return sInstance;
}

std::string OcclusalFacialSetupPlugin::disableEnemiesPreciseMode() const
{
    if ( occlusalFacialSetupWidget_ && occlusalFacialSetupWidget_->getPreciseMode() )
        return fmt::format( f_tr( "Not available when {} is active." ), name() );

    return {};
}

std::string OcclusalFacialSetupPlugin::disableReason_() const
{
    return {};
}

bool OcclusalFacialSetupPlugin::action()
{
    if ( isEnabled() )
        return enable( false );

    static const auto isDentalObjectsExist = []()
    {
        if ( const auto& jawPair = DataModel::getActiveJawPair() )
        {
            if ( DataModel::hasCrowns( jawPair ) || DataModel::hasTeeth( jawPair ) )
                return true;

            for ( const auto jawType : DataModel::getActiveJawTypes() )
            {
                if ( DataModel::getGingivaScan( jawPair, jawType ) )
                    return true;
            }
        }
        return false;
    };
    if ( isDentalObjectsExist() )
    {
        const std::string pluginName = HelpersUI::getPluginRibbonName( this );
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::YesNo,
              .name = pluginName + s_tr( " Warning!" ),
              .texts = { { s_tr(
                  "All dental objects (crowns, gingiva scan, teeth, gingiva) will be deleted. Continue?" ) } },
              .okYesCallback = [this]() { enable( true ); } } );
        return false;
    }
    return enable( true );
}

bool OcclusalFacialSetupPlugin::onSmilePluginEnable_()
{
    // usage was asked before this call, with form of the last time dialog was open
    updateInterface_();
    reset_();

    const auto lowerScan = DataModel::getJawScan( DataModel::getActiveJawPair(), JawType::Lower );
    const auto upperScan = DataModel::getJawScan( DataModel::getActiveJawPair(), JawType::Upper );
    const auto& jawScan = lowerScan ? lowerScan : upperScan;
    const auto& oppositeJawScan = lowerScan ? upperScan : nullptr;

    const auto jawType = jawScan->getJawType();
    setActiveJaw_( jawType, jawScan, oppositeJawScan );
    ActiveJaw::set( jawType );

    // Stop showing midplane (if enabled) but allow user to to turn it on manually.
    if ( auto midPlanePlugin = MidPlanePlugin::instance() )
    {
        if ( midPlanePlugin->isEnabled() )
        {
            midPlanePlugin->enable( false );
        }
    }

    DataModel::StageController::instance().setBlocked( true );

    return true;
}

bool OcclusalFacialSetupPlugin::onSmilePluginDisable_()
{
    if ( const auto step = sOcclusalFacialStep() )
        step->setStartWork( {} );

    DataModel::StageController::instance().setBlocked( false );

    apply_();

    reset_();
    occlusalFacialSetupWidget_.reset();

    return true;
}

void OcclusalFacialSetupPlugin::updateInterface_()
{
    const bool full = isFullInterface_();
    if ( full == fullInterface_ )
        return;
    fullInterface_ = full;
    updateJawUsage_();
}

bool OcclusalFacialSetupPlugin::jawSelectionShown_() const
{
    return ActiveJaw::switchersInPlugins() &&
        ( MLHelpers::getConfig<bool, "technical.OcclusalFacialSetupPlugin.AllowManualJawSelection">() ||
          ( fullInterface_ && DeveloperModePlugin::isDeveloperModeEnabled() ) );
}

ActiveJaw::Usage OcclusalFacialSetupPlugin::jawUsage_() const
{
    // With the switcher on screen the jaw is the user's to choose, and the button of the panel goes with it
    return jawSelectionShown_() ? ActiveJaw::Usage::Single : ActiveJaw::Usage::Fixed;
}

void OcclusalFacialSetupPlugin::connectDataOnEnable_()
{
    // Heard only while it is on: the jaw it works on is taken as it is enabled. Both jaws are never chosen
    // then, and a jaw with no scan is not one this plugin can show.
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() != Event::Type::JawTypeSelected )
                return;

            const auto eventData = reinterpret_cast<EventDataJawTypeSelected*>( event.data() );
            const auto& jawPair = DataModel::getActiveJawPair();
            if ( const auto jawScan = DataModel::getJawScan( jawPair, eventData->jawType ) )
                setActiveJaw_(
                    eventData->jawType, jawScan,
                    DataModel::getJawScan( jawPair, getOppositeJaw( eventData->jawType ) ) );
        } );
}

void OcclusalFacialSetupPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

void OcclusalFacialSetupPlugin::visibilityOnEnable_()
{}

std::function<void()> OcclusalFacialSetupPlugin::getApplyCallback_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const bool setupNotReady = !occlusalFacialSetupWidget_ || !occlusalFacialSetupWidget_->getLocalPlaneXf();
    const bool OFDirectionsNotSet = !jawPair->getGlobalFacialDirection() || !jawPair->getGlobalOcclusalDirection();
    if ( setupNotReady && OFDirectionsNotSet )
    {
        return {};
    }
    return [this]()
    {
        apply_();
        occlusalFacialSetupWidget_.reset();
        dialogIsOpen_ = false;
    };
}

Workflow::IWorkflowState::Work OcclusalFacialSetupPlugin::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    // The questions belong to the step; the dialog only passes them on, and so does the plugin layer that
    // still asks a plugin about work
    const auto step = sOcclusalFacialStep();
    return step && isAvailable() ? step->hasWork( jawPair ) : Workflow::IWorkflowState::Work{};
}

void OcclusalFacialSetupPlugin::reset_()
{
    CaseValidation::deleteCrownsAndRelationObjectsForFacialOcclusalSetup(
        DataModel::getActiveJawPair(), JawType::Upper );
    CaseValidation::deleteCrownsAndRelationObjectsForFacialOcclusalSetup(
        DataModel::getActiveJawPair(), JawType::Lower );
}

void OcclusalFacialSetupPlugin::apply_()
{
    if ( !occlusalFacialSetupWidget_ )
    {
        return;
    }

    auto jawPair = DataModel::getActiveJawPair();
    auto planeXf = occlusalFacialSetupWidget_->getLocalPlaneXf();
    if ( !planeXf )
        return;
    occlusalFacialSetupWidget_->setCameraTracking( false );

    const auto& xf = *planeXf;
    const auto facialAxis = xf.linearOnly( OcclusalFacialSetupWidget::getFacialAxisMeshDirection() );
    const auto occlusalAxis = xf.linearOnly(
        ( activeJawType_ == JawType::Lower ) ? OcclusalFacialSetupWidget::getOcclusialAxisMeshDirection()
                                             : -OcclusalFacialSetupWidget::getOcclusialAxisMeshDirection() );
    const auto& center = occlusalFacialSetupWidget_->getPlaneCenter() +
        ( occlusalFacialSetupWidget_->getPreciseMode() ? xf.b : MR::Vector3f{} );

    // The widget stays open on a refusal: the plane it holds is the only thing that can be corrected
    if ( const auto applied =
             DataModel::transformJawPairToDefaultFacialOcclusalAxis( jawPair, facialAxis, occlusalAxis, center );
         !applied )
    {
        Logs::error( "Occlusal Facial transforms are not applied: {}", applied.error() );
        return;
    }

    occlusalFacialSetupWidget_.reset();
    Logs::info( "Occlusal Facial transforms applied" );
}

void OcclusalFacialSetupPlugin::drawDialogContent_( ImGuiContext* ctx )
{
    // What this dialog can do right now changes as the points are placed, so the step is told it anew
    if ( const auto step = sOcclusalFacialStep() )
        step->setStartWork( getApplyCallback_() );

    updateInterface_();

    // Says which jaw, and lets it be picked where this dialog leaves the choice open: with no manual
    // selection it is a Fixed plugin, and the switcher then stands with one live segment - or is not
    // drawn at all in short form
    drawActiveJawHeader_();

    const MR::Vector2f buttonSize = { ImGuiHelpers::calcItemWidth( 2 ), style_->buttonHeight() };
    int preciseMode = occlusalFacialSetupWidget_->getPreciseMode() ? 1 : 0;
    const bool hasPlane = occlusalFacialSetupWidget_->hasPlane();

    SI::UI::sectionHeaderInline( _tr( "Select Mode" ) );

    // unscaled; 0 width fills available
    const MR::Vector2f switcherSize = { 0.f, SI::UI::getSegmentedSwitcherHeightUnscaled() };
    const std::vector<std::string> switcherDisableReasons = {
        std::string(), hasPlane ? std::string() : std::string( s_tr( "Add 3 points on surface by LMB." ) ) };
    if ( SI::UI::modeSwitcher(
             "##OcclusalFacialModeSwitcher",
             { std::string( s_tr( "Standard Mode" ) ), std::string( s_tr( "Precise Mode" ) ) }, preciseMode,
             switcherSize, switcherDisableReasons ) )
    {
        occlusalFacialSetupWidget_->setPreciseMode( preciseMode == 1 );
    }

    // What the button does, and under it the reason it cannot be pressed - one plate, as the ribbon shows both
    const bool isPreciseMode = occlusalFacialSetupWidget_ && occlusalFacialSetupWidget_->getPreciseMode();
    const std::string preciseModeReason = isPreciseMode ? s_tr( "Applicable for Standard Mode only." ) : std::string{};
    const char* preciseModeDisableReason = preciseModeReason.empty() ? nullptr : preciseModeReason.c_str();

    if ( SI::UI::button(
             SI::UI::ButtonType::Main, _tr( "Auto detect directions" ), buttonSize,
             _tr( "Find the occlusal and facial directions of the jaw automatically." ), preciseModeDisableReason ) )
    {
        detectDirections_();
    }

    ImGui::SameLine();

    if ( SI::UI::button(
             SI::UI::ButtonType::Main, _tr( "Auto detect points" ), buttonSize,
             _tr( "Place the three occlusal points on the jaw automatically." ), preciseModeDisableReason ) )
    {
        detect3Points_();
    }

    const MR::Vector2f switchJawButtonSize = { ImGuiHelpers::calcItemWidth( 1 ), style_->buttonHeight() };
    const auto switchJawLabel = s_tr( "Switch Jaw" ) + "##OcclusalFacialSetup";
    // Always live: with one jaw it is what moves that scan to the other, which is a setup of its own
    if ( SI::UI::button(
             SI::UI::ButtonType::Tertiary, switchJawLabel.c_str(), switchJawButtonSize,
             _tr( "Switch to the opposite jaw and reset all occlusal direction progress" ) ) )
    {
        const auto& jawPair = DataModel::getActiveJawPair();
        const bool directionsSet = jawPair->getGlobalFacialDirection() && jawPair->getGlobalOcclusalDirection();
        const bool widgetHasPlane = occlusalFacialSetupWidget_ && occlusalFacialSetupWidget_->hasPlane();
        if ( directionsSet || widgetHasPlane )
        {
            const std::string pluginName = HelpersUI::getPluginRibbonName( this );
            HelpersUI::ImGuiShowModalDialog(
                { .dialogType = HelpersUI::ModalDialogType::YesNo,
                  .name = fmt::format( f_tr( "{} Warning!" ), pluginName ),
                  .texts = { { s_tr( "Facial and occlusal directions will be reset. Continue?" ) } },
                  .okYesCallback = [this]() { switchJaws_(); } } );
        }
        else
            switchJaws_();
    }

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        const auto applyCallback = getApplyCallback_();
        const auto applyLabel = s_tr( "Apply" ) + "##OcclusalFacialSetup";
        const std::string applyDisableReason =
            applyCallback ? std::string{} : s_tr( "The directions are not set yet." );
        const MR::Vector2f applyButtonSize = { ImGuiHelpers::calcItemWidth( 1 ), style_->buttonHeight() };
        if ( SI::UI::button(
                 SI::UI::ButtonType::Main, applyLabel.c_str(), applyButtonSize, nullptr,
                 applyDisableReason.empty() ? nullptr : applyDisableReason.c_str() ) )
        {
            applyCallback();
        }
    }

    drawInfoPanel_( ctx );
}

void OcclusalFacialSetupPlugin::createDialogStyle_()
{
    style_ = std::make_unique<OcclusalFacialDialogStyle>();
}

void OcclusalFacialSetupPlugin::switchJaws_()
{
    DataModel::StageController::instance().setBlocked( false );
    reset_();
    DataModel::StageController::instance().setBlocked( true );
    DataModel::getActiveJawPair()->resetGlobalFacialOcclusalDirections();
    swapJawScans_( getOppositeJaw( activeJawType_ ) );

    // Reset to force widget rebuild for the reassigned scan (bypass the early-out guard in setActiveJaw_).
    activeJawType_ = JawType::Unknown;

    const auto& jawPair = DataModel::getActiveJawPair();
    const auto lowerScan = DataModel::getJawScan( jawPair, JawType::Lower );
    const auto upperScan = DataModel::getJawScan( jawPair, JawType::Upper );
    if ( lowerScan )
        setActiveJaw_( JawType::Lower, lowerScan, upperScan );
    else if ( upperScan )
        setActiveJaw_( JawType::Upper, upperScan, nullptr );

    // The scans changed places, the jaws did not; the choice only follows where the plugin did end up
    ActiveJaw::set( activeJawType_ );
}

void OcclusalFacialSetupPlugin::swapJawScans_( JawType targetJaw )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto targetJawScan = DataModel::getJawScan( jawPair, targetJaw );
    const auto currentJawScan = DataModel::getJawScan( jawPair, activeJawType_ );
    const auto targetJawObj = DataModel::getJaw( jawPair, targetJaw );
    const auto currentJawObj = DataModel::getJaw( jawPair, activeJawType_ );
    if ( targetJawScan && currentJawScan && targetJawObj && currentJawObj )
    {
        targetJawScan->detachFromParent();
        currentJawScan->detachFromParent();
        targetJawScan->setJawType( activeJawType_ );
        currentJawScan->setJawType( targetJaw );
        DataModel::addJawChild( targetJawObj, currentJawScan );
        DataModel::addJawChild( currentJawObj, targetJawScan );
    }
    else if ( currentJawScan && currentJawObj )
    {
        if ( targetJawObj )
        {
            currentJawScan->detachFromParent();
            currentJawScan->setJawType( targetJaw );
            DataModel::addJawChild( targetJawObj, currentJawScan );
        }
        else
        {
            currentJawObj->setJawType( targetJaw );
            currentJawScan->setJawType( targetJaw );
        }
    }
}

void OcclusalFacialSetupPlugin::setActiveJaw_(
    JawType jawType, const std::shared_ptr<DataModel::JawScan>& jawScan,
    const std::shared_ptr<DataModel::JawScan>& oppositeJawScan )
{
    if ( activeJawType_ == jawType && occlusalFacialSetupWidget_ )
    {
        return;
    }
    activeJawType_ = jawType;
    occlusalFacialSetupWidget_.reset();
    jawScan->setVisible( true );
    occlusalFacialSetupWidget_ =
        std::make_shared<OcclusalFacialSetupWidget>( viewer, activeJawType_, jawScan, oppositeJawScan );
    if ( DataModel::getActiveJawPair()->getGlobalFacialDirection() &&
         DataModel::getActiveJawPair()->getGlobalOcclusalDirection() )
    {
        const auto normal = DataModel::getActiveJawPair()->getGlobalOcclusalDirection().value();
        const auto forward = DataModel::getActiveJawPair()->getGlobalFacialDirection().value();
        occlusalFacialSetupWidget_->createPlane( {}, activeJawType_ == JawType::Lower ? normal : -normal, forward );
    }
    occlusalFacialSetupWidget_->signalPlaneDone.connect(
        [this]()
        {
            if ( const auto plugin1view = std::dynamic_pointer_cast<MR::SetViewportConfigPresetMenuItem>(
                     MR::RibbonSchemaHolder::schema().items["Single Viewport"].item ) )
            {
                plugin1view->action();
            }
            if ( occlusalFacialSetupWidget_->isPlaneBuildFromPoints() )
            {
                const auto& planeNormal = occlusalFacialSetupWidget_->getPlaneNormal();
                const auto& planeCenter = occlusalFacialSetupWidget_->getPlaneCenter();
                const MR::Vector3f observedPoint = occlusalFacialSetupWidget_->getObservedPoint();
                CameraUtils::setCamera(
                    MR::Viewer::instanceRef().viewport_list[0].id, planeCenter - observedPoint,
                    activeJawType_ == JawType::Lower ? planeNormal : -planeNormal,
                    CameraUtils::defaultCameraFitScale() );
            }
        } );
    if ( oppositeJawScan )
    {
        oppositeJawScan->setVisible( false );
    }
}

void OcclusalFacialSetupPlugin::drawInfoPanelContent_( ImGuiContext* ) const
{
    if ( !occlusalFacialSetupWidget_ )
        return;

    // No Spacing between: an item of no size of its own still costs the spacing before it, and the hints
    // would stand two of them under the caption
    // Wrapped, not broken by hand: a translation is longer than the line the design drew it on
    ImGui::TextWrapped( "%s", _tr( "For manual setup Occlusal and Facial direction:" ) );

    if ( ImGui::BeginTable( "Info table###OcclusalFacialPlugin", 2 ) )
    {
        // The icons of the panel are drawn in the colour it gives them, not in the one it writes in
        auto drawIcon = []( const std::string& iconFile )
        {
            SI::UI::icon(
                iconFile, SI::UI::cHintIconHeightUnscaled,
                SI::UI::styleColor( SI::UI::cInfoFrameStyle, HelpersUI::Style::iconColorKey ) );
        };

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex( 0 );
        ImGui::AlignTextToFramePadding(); // To align text with text in ImGui::InputText lower
        if ( !occlusalFacialSetupWidget_->getPreciseMode() )
        {
            ImGui::Text( "%s", _tr( "Add Point on Surface" ) );
            ImGuiHelpers::setEnabledTooltipIfHovered(
                _tr( "Place 3 occlusal points on the jaw scan to define its plane." ) );

            ImGui::TableSetColumnIndex( 1 );

            // What a hint says of the control is written in the smaller font, all through this column
            HelpersUI::WithStyle hintStyle( SI::UI::cInfoFrameHintStyle );
            drawIcon( SI::UI::cMouseLeftIcon );
            ImGui::SameLine( 0.f, ImGui::GetStyle().ItemInnerSpacing.x );
            const std::string labelText =
                std::to_string( occlusalFacialSetupWidget_ ? occlusalFacialSetupWidget_->getPointsCount() : 0 ) + "/3";

            // The height comes from the frame padding of the style, the width is the design's own number;
            // the helper of MeshLib is what puts the text in the middle of that width
            constexpr float cCounterWidthUnscaled = 36.f;
            HelpersUI::WithStyle valueStyle( SI::UI::cInfoFrameValueStyle );
            MR::UI::inputTextCenteredReadOnly(
                "##AsLabelOcclusalFacialPlugin", labelText, cCounterWidthUnscaled * MR::UI::scale(),
                ImGui::GetStyleColorVec4( ImGuiCol_Text ) );
        }
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex( 0 );
        if ( !occlusalFacialSetupWidget_->getPreciseMode() )
        {
            ImGui::AlignTextToFramePadding();
            ImGui::Text( "%s", _tr( "Delete Point" ) );
            ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Hold Shift and click a placed point to remove it." ) );

            ImGui::TableSetColumnIndex( 1 );

            HelpersUI::WithStyle hintStyle( SI::UI::cInfoFrameHintStyle );
            ImGui::AlignTextToFramePadding();
            ImGui::Text( "Shift +" );
            ImGui::SameLine( 0.f, ImGui::GetStyle().ItemInnerSpacing.x );
            drawIcon( SI::UI::cMouseLeftIcon );
        }
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex( 0 );
        ImGui::AlignTextToFramePadding();
        std::string text1 =
            !occlusalFacialSetupWidget_->getPreciseMode() ? s_tr( "Set Facial Direction" ) : s_tr( "Rotate camera" );
        std::string text2 = !occlusalFacialSetupWidget_->getPreciseMode() ? s_tr( "to face green arrow" )
                                                                          : s_tr( "to set up directions" );
        ImGui::Text( "%s", text1.c_str() );
        const std::string rotateCamTooltip = fmt::format( f_tr( "Rotate camera {}." ), text2 );
        ImGuiHelpers::setEnabledTooltipIfHovered( rotateCamTooltip.c_str() );

        ImGui::TableSetColumnIndex( 1 );
        {
            HelpersUI::WithStyle hintStyle( SI::UI::cInfoFrameHintStyle );
            drawIcon( SI::UI::cRotateArrowIcon );
            ImGui::SameLine( 0.f, ImGui::GetStyle().ItemInnerSpacing.x );
            drawIcon( SI::UI::cCameraIcon );
            ImGui::SameLine( 0.f, ImGui::GetStyle().ItemInnerSpacing.x );
            ImGui::AlignTextToFramePadding();
            ImGui::Text( "%s", text2.c_str() );
        }

        if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        {
            // This block will be useful when FastForward functionality will be returned back to application
            // Now (23.07.2025) Next button not active before manual inpun in OF-setup plugin
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex( 0 );
            ImGui::AlignTextToFramePadding(); // align with pseudo button text
            ImGui::Text( "%s", _tr( "Automatic Occlusal/Facial Setup" ) );

            ImGui::TableSetColumnIndex( 1 );
            ImGui::AlignTextToFramePadding(); // align with pseudo button text
            // What the hint says of the control, in the smaller font of a hint
            HelpersUI::WithStyle hintStyle( SI::UI::cInfoFrameHintStyle );
            const float innerSpacing = ImGui::GetStyle().ItemInnerSpacing.x;
            ImGui::Text( "%s", _tr( "Click" ) );
            ImGui::SameLine( 0.f, innerSpacing );

            // The caption is longer than a key, so the frame follows the text instead of the design's size
            SI::UI::hintKey( _tr( "Next" ), {} );
            ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Proceed to Articulation." ) );

            ImGui::SameLine( 0.f, innerSpacing );
            // An svg of the design and not the character: the font of the web build carries no arrow
            drawIcon( SI::UI::cRightArrowIcon );
            ImGui::SameLine( 0.f, innerSpacing );
            ImGui::AlignTextToFramePadding();
            ImGui::Text( "%s", _tr( "AI Segmentation" ) );
        }
        ImGui::EndTable();
    }
}

void OcclusalFacialSetupPlugin::detectDirections_()
{
    const auto jawPair = DataModel::getActiveJawPair();
    if ( auto jawScan = DataModel::getJawScan( jawPair, activeJawType_ ) )
    {
        float thickness =
            MLHelpers::getConfig<float, "technical.OcclusalFacialSetupPlugin.DentalDirectionsAutodetectionThickness">();
        if ( auto out = Geometry::OcclusalDirectionDetector::detectByThickness( *jawScan->meshPtr(), thickness ) )
            if ( occlusalFacialSetupWidget_ )
            {
                occlusalFacialSetupWidget_->createPlane( out.center, out.plane.n, out.facial );
            }
    }
}

void OcclusalFacialSetupPlugin::detect3Points_()
{
    const auto jawPair = DataModel::getActiveJawPair();
    if ( auto jawScan = DataModel::getJawScan( jawPair, activeJawType_ ) )
    {
        float thickness =
            MLHelpers::getConfig<float, "technical.OcclusalFacialSetupPlugin.DentalDirectionsAutodetectionThickness">();
        auto points =
            Geometry::OcclusalDirectionDetector::detectThreePointsByThickness( *jawScan->meshPtr(), thickness );
        if ( occlusalFacialSetupWidget_ && points.size() == 3 )
        {
            occlusalFacialSetupWidget_->createPlaneFromPoints( points );
        }
    }
}

MR_REGISTER_RIBBON_ITEM( OcclusalFacialSetupPlugin )
