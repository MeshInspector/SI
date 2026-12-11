#include "StagingPlugin.h"

#include "ExportLazyPlugin.h"
#include "Pontic/PonticPositioner.h"
#include "StagingWidget.h"

#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "SmileInspectorCommonPlugins/HistoryActions.h"
#include "SmileInspectorCommonPlugins/IPRValuesPlugin.h"
#include "SmileInspectorCommonPlugins/MechanicalArticulator/VirtualBiteController.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/TeethContactsTacker.h"
#include "SmileInspectorCommonPlugins/TeethMovementTableWidget.h"
#include "SmileInspectorCommonPlugins/ToothAxes.h"
#include "SmileInspectorCommonPlugins/ToothStatusLabels.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DentalGeometry/StagingCollisionResolve.h"
#include "DentalGeometry/TeethContacts.h"

#include "DataModelUtils/i18n.h"
#include "DataModelUtils/ToothChartUtils.h"
#include "DataModelUtils/Workflow/WorkflowStepStaging.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/TeethContact.h"
#include "DataModel/TeethIPRUtils.h"
#include "DataModel/TeethTransforms.h"
#include "DataModel/ToothStagesUtils.h"

#include "MRMesh/MRChangeXfAction.h"
#include "MRMesh/MRCombinedHistoryAction.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"

const std::string STAGING_PLUGIN_NAME = "Staging";

namespace
{

// The two switches over the table, as the design draws them
constexpr char cShowIprIcon[] = "staging_show_IPR.svg";
constexpr char cShowToothPathsIcon[] = "staging_show_tooth_paths.svg";
// the two buttons under the frame, drawn by the full form only
constexpr char cTrajectoriesIcon[] = "staging_trajectories.svg";
constexpr char cVelocityVectorsIcon[] = "staging_velocity_vectors.svg";
constexpr float cVisibilitySwitchSizeUnscaled = 40.f;
constexpr float cVisibilitySwitchIconSizeUnscaled = 24.f;

// Step this dialog drives; Workflow::registerDefaultSteps makes it, so it stands there from startup
Workflow::Staging::Step* sStagingStep()
{
    return dynamic_cast<Workflow::Staging::Step*>( Workflow::getStep( WorkflowType::Staging ) );
}

void updateTeethXf( const DentalBitset& tids )
{
    const auto& activeJawPair = DataModel::getActiveJawPair();
    const int activeStageIndex = DataModel::getActiveStageIndex();
    MR::AppendHistory<SI::HistoryActions::TeethStagesChanged>( tids );

    for ( const auto tid : tids )
    {
        const auto tooth = DataModel::getTooth( activeJawPair, tid );

        if ( !DataModel::isToothStageExists( activeJawPair, tid, activeStageIndex ) )
        {
            DataModel::addToothStage(
                tooth, activeStageIndex, tooth->xf(), DataModel::StagingKeyPointType::Manual,
                DataModel::MovementFilter{}, DataModel::ToothMotionType::All,
                DataModel::StagingKeyPointOrigin::Doctor );
        }
        else
        {
            DataModel::setToothStageTransform( activeJawPair, tid, activeStageIndex, tooth->xf() );
        }
    }

    EventDataTeethChanged eventData{ tids };
    DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
}

// The progress dialog gives this one line about 440 px wide, so the phase names stay short on purpose.
std::string sResolvePhaseName( StagingCollisionResolve::ResolvePhase phase )
{
    switch ( phase )
    {
    case StagingCollisionResolve::ResolvePhase::Planner:
        return s_tr( "Rebuilding the plan" );
    case StagingCollisionResolve::ResolvePhase::PlannerWithResolver:
        return s_tr( "Rebuilding + fixing" );
    case StagingCollisionResolve::ResolvePhase::Resolver:
        return s_tr( "Fixing the plan" );
    }
    return {};
}

std::string sResolveProgressText( const StagingCollisionResolve::ResolveProgress& state )
{
    return fmt::format(
        f_tr( "{}: {} teeth, {:.2f} mm" ), sResolvePhaseName( state.phase ), state.problemTeeth, state.maxDepth );
}

StagingCollisionResolve::ResolveProgressCallback sResolveProgressCallback()
{
    // the run asks between candidates, thousands of times, so the text is built only when it actually changes
    return [last = StagingCollisionResolve::ResolveProgress{ .problemTeeth = -1 },
            lastProgress = 0.f]( float progress, const StagingCollisionResolve::ResolveProgress& state ) mutable
    {
        if ( last.phase != state.phase || last.problemTeeth != state.problemTeeth ||
             std::abs( last.maxDepth - state.maxDepth ) > 1e-4f )
        {
            last = state;
            MR::ProgressBar::forceSetTaskName( sResolveProgressText( state ) );
        }
        lastProgress = std::max( progress, lastProgress );
        return MR::ProgressBar::callBackSetProgress( lastProgress );
    };
}

std::string sReliefContactList( const StagingCollisionResolve::IPRReliefPlan& reliefPlan )
{
    std::string contacts;
    for ( const StagingCollisionResolve::IPRReliefStep& step : reliefPlan.steps )
    {
        contacts += contacts.empty() ? "(" : ", ";
        contacts += fmt::format(
            "{}-{} {:.2f} mm", step.toothPair.toothId.linkedLabel(), step.toothPair.nextToothId.linkedLabel(),
            step.value );
    }
    return contacts + ")";
}

std::vector<std::string> sPartialResolveTexts(
    const StagingCollisionResolve::ResolveReport& report, const StagingCollisionResolve::IPRReliefPlan& reliefPlan,
    bool iprAlreadyAdded )
{
    std::vector<std::string> texts{ s_tr( "Some collisions are still there after the resolve." ) };
    texts.push_back(
        fmt::format(
            f_tr( "Teeth in a collision: {} -> {}. Deepest overlap: {:.2f} -> {:.2f} mm." ),
            report.problemToothCountBefore, report.problemToothCountAfter, report.maxDepthBefore,
            report.maxDepthAfter ) );
    if ( report.addedStageCount > 0 )
    {
        texts.push_back( fmt::format( f_tr( "The treatment plan got {} stages longer." ), report.addedStageCount ) );
    }
    if ( iprAlreadyAdded )
    {
        texts.push_back(
            report.noIPRAllowanceLeft
                ? fmt::format(
                      f_tr( "{:.2f} mm of IPR was added; no contact still in a collision has any allowance left." ),
                      report.iprAddedAlong )
                : fmt::format(
                      f_tr( "{:.2f} mm of IPR was added over several rounds of the resolve." ),
                      report.iprAddedAlong ) );
    }
    if ( reliefPlan.steps.empty() || iprAlreadyAdded )
    {
        texts.push_back( s_tr( "Keep this partial result, or leave the plan as it was?" ) );
        return texts;
    }
    texts.push_back(
        fmt::format(
            f_tr( "{:.2f} mm of IPR over {} contacts, planned at the start, would clear what is left:" ),
            reliefPlan.totalValue, reliefPlan.steps.size() ) );
    texts.push_back( sReliefContactList( reliefPlan ) );
    if ( reliefPlan.shortOfNeedCount > 0 )
    {
        texts.push_back(
            fmt::format(
                f_tr( "At {} of them the IPR limit allows less than the collision needs." ),
                reliefPlan.shortOfNeedCount ) );
    }
    texts.push_back( s_tr( "Add that IPR and resolve again, keep the partial result, or leave the plan as it was?" ) );
    return texts;
}

} // namespace

struct StagingDialogStyle : public BaseDialogStyle
{
    StagingDialogStyle()
    {
        // read-only builds (doctor / patient viewers) get a shorter version of the same help text
        infoTooltipText_ = MLHelpers::getConfig<bool, "technical.Plugins.StagingPlugin.readOnly">()
            ? _t( "<b>What:</b><br><tab>Split movement into treatment steps.<br><b>How:</b><br>"
                  "<tab>1. Click the icon below each tooth number to separate rotation and translation movements.<br>"
                  "<tab>2. Use <b>Show Trajectories</b> or <b>Velocity Vectors</b> to visualize and review "
                  "movements.<br>" )
            : _t( "<b>What:</b><br><tab>Split movement into treatment steps.<br><b>How:</b><br>"
                  "<tab>1. Select a speed strategy (average or maximum).<br>"
                  "<tab>2. Apply staging to generate steps automatically.<br>"
                  "<tab>3. Drag lines in the table to adjust timing and duration for each tooth.<br>"
                  "<tab>4. Click the icon below each tooth number to separate rotation and translation movements.<br>"
                  "<tab>5. Use <b>Show Trajectories</b> or <b>Velocity Vectors</b> to visualize and review "
                  "movements.<br>" );
        dialogWidth_ = MLHelpers::getConfig<float, "technical.Plugins.StagingPlugin.DialogStyle.dialogWidth">();
        isResizable_ = true;

        dialogHeight_ = MLHelpers::getConfig<float, "technical.Plugins.StagingPlugin.DialogStyle.dialogHeight">();

        buttonWidth_ = MLHelpers::getConfig<float, "technical.Plugins.StagingPlugin.DialogStyle.buttonWidth">();
        buttonHeight_ = MLHelpers::getConfig<float, "technical.Plugins.StagingPlugin.DialogStyle.buttonHeight">();
        iconSize_ = MLHelpers::getConfig<float, "technical.Plugins.StagingPlugin.DialogStyle.iconSize">();
        subwindowBackgroundColor_ =
            MLHelpers::getConfig<MR::Color, "technical.Plugins.StagingPlugin.DialogStyle.subwindowBackgroundColor">();
    }

    float dialogHeight() { return dialogHeight_; }

    float buttonWidth() { return scaleScreenPoint( buttonWidth_ ); }
    float buttonHeight() { return scaleScreenPoint( buttonHeight_ ); }
    float iconSize() { return iconSize_; }

    float dialogHeight_ = FLT_MAX; // as a fraction of window height

    float buttonWidth_ = FLT_MAX;
    float buttonHeight_ = FLT_MAX;
    float iconSize_ = FLT_MAX;

    MR::Color subwindowBackgroundColor_;
};

StagingPlugin::StagingPlugin()
  : PluginParent( STAGING_PLUGIN_NAME, WorkflowType::Staging, MR::StatePluginTabs::Other, "workflow_staging" )
{
    dataConnectionPersistent_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            bool stagingActive = isActive();
            bool finalStageActive = DataModel::StageController::instance().isFinalActive();
            bool teethStagingChanged = event.type() == Event::Type::TeethStagingChanged;
            bool teethStatusChanged = event.type() == Event::Type::TeethStatusChanged;

            // plan staged already is user's to reset, so dialog only warns; whether one not staged yet is to be
            // staged is step's to say, by data of case
            if ( !stagingActive && ( teethStatusChanged || ( teethStagingChanged && finalStageActive ) ) &&
                 DataModel::StageController::instance().count() > 2 )
            {
                stagingMaybeNeeded_ = true;
            }

            if ( event.type() == Event::Type::TeethStagingChanged )
            {
                updateDialogSizeNeeded_ = true;
                updateDialogSizeConstraintsNeeded_ = true;
            }
        } );
}

StagingPlugin* StagingPlugin::instance()
{
    if ( auto it = MR::RibbonSchemaHolder::schema().items.find( STAGING_PLUGIN_NAME );
         it != MR::RibbonSchemaHolder::schema().items.end() )
    {
        return std::dynamic_pointer_cast<StagingPlugin>( it->second.item ).get();
    }
    return nullptr;
}

void StagingPlugin::setActiveJaw( const JawType activeJawType )
{
    activeJawType_ = activeJawType;

    if ( const auto stagingWidget = StagingWidget::instance() )
    {
        stagingWidget->setActiveJaw( activeJawType );
    }

    updateDialogSizeConstraintsNeeded_ = true;
    updateDialogSizeNeeded_ = true;
}

void StagingPlugin::connectDataOnEnable_()
{
    // Heard only while it is on, the only time the staging widget shows a jaw. Both jaws are never
    // chosen then, and the enable takes the jaw before this.
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::JawTypeSelected )
            {
                const auto eventData = reinterpret_cast<EventDataJawTypeSelected*>( event.data() );
                if ( eventData->jawType != JawType::Unknown )
                    setActiveJaw( eventData->jawType );
            }
        } );
}

void StagingPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

bool StagingPlugin::isReadOnly() const
{
    return readOnly_;
}

std::string StagingPlugin::disableReason_() const
{
    return {};
}

void StagingPlugin::drawDialogContent_( ImGuiContext* )
{
    if ( const bool full = isFullInterface_(); full != fullInterface_ )
    {
        fullInterface_ = full;
        updateDialogSizeNeeded_ = true;
        updateDialogSizeConstraintsNeeded_ = true;
    }

    // First in dialog, as in every plugin, not inside frame of table
    drawActiveJawHeader_();

    if ( !readOnly_ )
    {
        drawStrategySelectButtons_();
        drawResolveCollisionsButton_();
    }

    float currentY = ImGui::GetCursorPosY();
    ImGui::PushStyleColor( ImGuiCol_ChildBg, MR::Color( style()->subwindowBackgroundColor_ ) );

    ImGuiStyle& imguiStyle = ImGui::GetStyle();
    float oldRounding = ImGui::GetStyle().ChildRounding;

    imguiStyle.ChildRounding = style_->windowRoundingRadius();

    const float spacing = imguiStyle.ItemSpacing.y;
    // trajectories buttons, drawn by the full form only
    float heightBelowSubwindow = fullInterface_ ? style()->buttonHeight() + 2 * spacing : spacing;

    // The frame around the table is a surface of the same kind as the dialog, so it stands on the same
    // style. It has to be pushed again: Begin keeps the padding on the window, and by the time the content
    // is drawn the guard of drawDialog is long gone - BeginChild would take the padding of ImGui's own
    {
        HelpersUI::WithStyle frameStyle( SI::UI::cDialogBaseStyle );
        ImGui::BeginChild(
            "Staging Widget Subwindow", ImVec2( 0, dialogChangedSize_.y - currentY - heightBelowSubwindow ),
            ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse );
    }

    // the short form opens the frame with the table itself, as the design draws it; the full one keeps the line
    // with the hint over it
    if ( fullInterface_ )
        drawSeparatorWithTooltip_();

    currentY += ImGui::GetCursorPosY();

    // Only inside drawing we can correctly calculate all elements dimensions
    // because of window style parameters manipulations inside its wrapper
    if ( updateDialogSizeNeeded_ )
    {
        updateDialogSize_( currentY );
        updateDialogSizeNeeded_ = false;
    }
    if ( updateDialogSizeConstraintsNeeded_ )
    {
        updateDialogSizeConstraints_( currentY );
        updateDialogSizeConstraintsNeeded_ = false;
    }

    drawStagingWidget_( currentY );

    // NOTE: when adding new UI elements to dialog content below this point,
    // calcUIHeightExceptScrollableTable_() method should be updated

    if ( !readOnly_ )
    {
        drawResetButton_();
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Clear the current staging and restore initial settings." ) );

        ImGui::SameLine();
        drawPonticsVisibilityButton_();

        ImGui::SameLine();
        drawIprAdjustButton_();
    }
    else
    {
        ImGui::Dummy( ImVec2( 0, 0 ) ); // to draw TableVisibilitySwitches correctly
    }

    drawTableVisibilitySwitches_();

    ImGui::EndChild();

    imguiStyle.ChildRounding = oldRounding;
    ImGui::PopStyleColor();

    if ( fullInterface_ )
        drawMovementVisualisationButtons_();

    drawStagingResetWarning_();
}

void StagingPlugin::loadConfigParameters_()
{
    readOnly_ = MLHelpers::getConfig<bool, "technical.Plugins.StagingPlugin.readOnly">();
}

void StagingPlugin::drawSeparatorWithTooltip_()
{
    // what the table shows, then what its two menus do: the drawing of a tooltip breaks the lines at <br>
    const std::string infoTooltip = s_tr(
        "Shows the movement of each tooth per step (rows = steps, columns = teeth). Cells are filled when staging is "
        "applied.<br>Right-click a cell: add or delete a stage for that tooth.<br>Right-click a stage number: add or "
        "delete stages for all teeth." );
    // compact: the frame of the table spaces its content itself
    SI::UI::separatorWithInfo( infoTooltip.c_str(), "", true );
}

void StagingPlugin::drawTableVisibilitySwitches_()
{
    const float side = scaleScreenPoint( cVisibilitySwitchSizeUnscaled );
    const MR::Vector2f buttonSize{ side, side };
    // buttonIconicSvg rasterizes at the size it is handed, so this one is scaled already
    const float iconSide = scaleScreenPoint( cVisibilitySwitchIconSizeUnscaled );
    const MR::Vector2f iconSize{ iconSide, iconSide };

    // Right-aligned to the content of the frame, so the switches end a frame padding away from its border.
    // SameLine counts its offset from the window and not from the content, hence the cursor in the sum.
    // Only as many as the room left after the buttons of the row holds: both, the IPR one alone, or none
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float contentRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    const float rowEnd = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + ImGui::GetScrollX();
    const float room = contentRight - rowEnd - spacing;
    const int count = room >= 2.f * buttonSize.x + spacing ? 2 : ( room >= buttonSize.x ? 1 : 0 );
    if ( count == 0 )
        return;
    ImGui::SameLine( contentRight - float( count ) * buttonSize.x - float( count - 1 ) * spacing );

    // The svg button only reports the click, where the push button of the png path flipped the state itself
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Option, cShowIprIcon, iconSize, "##ShowIPR_StagingPlugin", buttonSize,
             _tr( "Show IPR" ), nullptr, ImGuiHelpers::IconVAlign::Center, ImGuiKey_None, false, iprVisible_ ) )
    {
        iprVisible_ = !iprVisible_;
        if ( auto stagingWidget = StagingWidget::instance() )
        {
            stagingWidget->setIprVisible_( iprVisible_ );
        }
    }

    if ( count < 2 )
        return;
    ImGui::SameLine();

    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Option, cShowToothPathsIcon, iconSize, "##ShowToothPaths_StagingPlugin", buttonSize,
             _tr( "Show Tooth Paths" ), nullptr, ImGuiHelpers::IconVAlign::Center, ImGuiKey_None, false,
             toothPathsVisible_ ) )
    {
        toothPathsVisible_ = !toothPathsVisible_;
        if ( auto stagingWidget = StagingWidget::instance() )
        {
            stagingWidget->setToothPathsVisible_( toothPathsVisible_ );
        }
    }
}

void StagingPlugin::updateDialogSize_( const float heightAbove )
{
    if ( auto stagingWidget = StagingWidget::instance() )
    {
        if ( style() == nullptr )
        {
            createDialogStyle_();
        }

        float windowHeight = ImGui::GetMainViewport()->Size.y;
        float dialogHeight = std::min(
            style()->dialogHeight() * windowHeight,
            stagingWidget->desiredCanvasHeight() + calcUIHeightExceptScrollableTable_( stagingWidget, heightAbove ) );

        dialogChangedSize_ = ImVec2( dialogChangedSize_.x, dialogHeight );
    }
}

void StagingPlugin::updateDialogSizeConstraints_( const float heightAbove )
{
    if ( auto stagingWidget = StagingWidget::instance() )
    {
        if ( style() == nullptr )
        {
            createDialogStyle_();
        }

        float uiHeight = calcUIHeightExceptScrollableTable_( stagingWidget, heightAbove );

        minimumSize_ = { 2 * style()->buttonWidth() + 60.f, uiHeight + stagingWidget->minimalCanvasHeight() };
        maximumSize_ = { FLT_MAX, stagingWidget->desiredCanvasHeight() + uiHeight };
    }
}

void StagingPlugin::drawStrategySelectButtons_()
{
    const float menuScaling = MR::UI::scale();

    SI::UI::sectionHeaderInline( _tr( "Movement Presets" ) );

    ImGui::SetNextItemWidth( 160.0f * menuScaling );
    // a strategy brings parameters of its own, and the full form shows them: the table is laid out again
    if ( SI::UI::combo( _tr( "Strategy" ), (int*)&stagingStrategy_, StagingStrategies::strategyNames ) )
    {
        updateDialogSizeNeeded_ = true;
        updateDialogSizeConstraintsNeeded_ = true;
    }

    // As wide as its caption, which a translation makes longer; right-aligned, so the width is taken first
    const auto applyStrategyLabel = s_tr( "Apply" ) + "##ApplyStrategy_StagingPlugin";
    const MR::Vector2f applyStrategyButtonSize{
        SI::UI::buttonWidth( SI::UI::ButtonType::Secondary, applyStrategyLabel ), 32 * menuScaling };
    // Ends where the content does, the window padding away from the border. SameLine counts its offset from the
    // window and not from the content, hence the cursor in the sum - taken on the new line under the combo
    const float contentRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::SameLine( contentRight - applyStrategyButtonSize.x );
    if ( SI::UI::button(
             SI::UI::ButtonType::Secondary, applyStrategyLabel.c_str(), applyStrategyButtonSize,
             _tr( "Rebuild staging using selected strategy" ) ) )
    {
        const auto activeJawPair = DataModel::getActiveJawPair();
        if ( !activeJawPair )
        {
            Logs::error( "Failed to find jaw pair for empty stage creation" );
            return;
        }

        const DentalBitset changedIds = DataModel::getTeethIds( activeJawPair );
        SCOPED_HISTORY( _t( "Apply Strategy" ) );

        MR::AppendHistory<SI::HistoryActions::StagesAndTeethStagesChanged>( changedIds );
        MR::AppendHistory<SI::HistoryActions::IPRChanged>(); // the strategy rearranges the IPR of the jaw

        if ( stagingStrategy_ == StagingStrategies::Strategy::Simple )
        {
            StagingStrategies::applySimpleStrategy( activeJawPair, activeJawType_, simpleStrategyParam_ );
        }
        else if ( stagingStrategy_ == StagingStrategies::Strategy::DistalizationHalf )
        {
            distalizationStrategyParams_.fraction = 2;
            StagingStrategies::applyDistalizationStrategy(
                activeJawPair, activeJawType_, distalizationStrategyParams_ );
        }
        else if ( stagingStrategy_ == StagingStrategies::Strategy::DistalizationThird )
        {
            distalizationStrategyParams_.fraction = 3;
            StagingStrategies::applyDistalizationStrategy(
                activeJawPair, activeJawType_, distalizationStrategyParams_ );
        }
        else if ( stagingStrategy_ == StagingStrategies::Strategy::DistalizationFrog )
        {
            StagingStrategies::applyFrogDistalizationStrategy(
                activeJawPair, activeJawType_, frogDistalizationStrategyParams_ );
        }

        SI::HistoryActions::correctExtractedOnStageTeethStatusWithHistory(
            DataModel::getActiveJawPair(), DataModel::StageController::instance().getFinal().index );

        const DentalBitset allPonticIds = DataModel::getTeethIds(
            DataModel::getActiveJawPair(), JawType::Unknown, DataModel::ExactToothType::Pontic );
        PonticPositioner::resetOrphanedPontics( allPonticIds );

        EventDataTeethChanged eventData{ changedIds };
        DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );

        update3dPathWidgets_();
    }

    // the parameters of a strategy are its fine tuning: the short form applies it as it is
    if ( !fullInterface_ )
        return;

    // A section of its own, always open, as the design of the full form has it, and closed by a line
    SI::UI::sectionHeaderInline( _tr( "Strategy Parameters" ) );
    {
        // a stage number has three digits at most, and the field of a stepper holds that many
        constexpr int cMaxStartStage = 200;
        const float stepperFieldWidth = 40.f * menuScaling;

        if ( stagingStrategy_ == StagingStrategies::Strategy::Simple )
        {
            ImGui::SetNextItemWidth( 160.0f * menuScaling );
            SI::UI::combo( _tr( "Speed" ), (int*)&simpleStrategyParam_.speed, StagingStrategies::stagingSpeedNames );

            SI::UI::inputIntStepper(
                _tr( "Start stage" ), simpleStrategyParam_.startStage, 0, cMaxStartStage, stepperFieldWidth );

            ImGui::SameLine();
            ImGui::SetNextItemWidth( 160.0f * menuScaling );
            SI::UI::combo(
                _tr( "Motion Type" ), (int*)&simpleStrategyParam_.motionType, DataModel::toothMotionTypeNames );
        }
        else if (
            stagingStrategy_ == StagingStrategies::Strategy::DistalizationHalf ||
            stagingStrategy_ == StagingStrategies::Strategy::DistalizationThird )
        {
            ImGui::SetNextItemWidth( 160.0f * menuScaling );
            SI::UI::combo(
                _tr( "Speed" ), (int*)&distalizationStrategyParams_.speed, StagingStrategies::stagingSpeedNames );

            ImGui::SameLine();
            SI::UI::checkbox( _tr( "By quadrant" ), &distalizationStrategyParams_.quadrantWise );

            SI::UI::inputIntStepper(
                _tr( "Start stage" ), distalizationStrategyParams_.startStage, 0, cMaxStartStage, stepperFieldWidth );

            ImGui::SameLine();
            ImGui::SetNextItemWidth( 160.0f * menuScaling );
            SI::UI::combo(
                _tr( "Motion Type" ), (int*)&distalizationStrategyParams_.motionType, DataModel::toothMotionTypeNames );
        }
        else if ( stagingStrategy_ == StagingStrategies::Strategy::DistalizationFrog )
        {
            ImGui::SetNextItemWidth( 160.0f * menuScaling );
            SI::UI::combo(
                _tr( "Speed" ), (int*)&frogDistalizationStrategyParams_.speed, StagingStrategies::stagingSpeedNames );

            ImGui::SameLine();
            SI::UI::checkbox( _tr( "By quadrant" ), &frogDistalizationStrategyParams_.quadrantWise );

            ImGui::SameLine();

            SI::UI::inputIntStepper(
                _tr( "Iteration Stage Count" ), frogDistalizationStrategyParams_.iterationStageCount, 1, 99,
                stepperFieldWidth );

            SI::UI::inputIntStepper(
                _tr( "Start stage" ), frogDistalizationStrategyParams_.startStage, 0, cMaxStartStage,
                stepperFieldWidth );

            ImGui::SameLine();
            ImGui::SetNextItemWidth( 160.0f * menuScaling );
            SI::UI::combo(
                _tr( "Motion Type" ), (int*)&frogDistalizationStrategyParams_.motionType,
                DataModel::toothMotionTypeNames );
        }
    }
    SI::UI::separator();
}

void StagingPlugin::drawStagingWidget_( const float heightAbove )
{
    // the widget is disabled before this plugin, and this plugin keeps drawing when its own closing is vetoed
    if ( auto stagingWidget = StagingWidget::instance(); stagingWidget && stagingWidget->isActive() )
    {
        float heightTakenByOtherUIElements = calcUIHeightExceptScrollableTable_( stagingWidget, heightAbove );

        // The width it really has, taken where it is drawn - inside the frame, so the padding of the frame
        // is already out of it. Measured rather than worked out of the dialog, which left the table wider
        // than the frame it stands in and had to be trimmed by a margin of its own
        stagingWidget->setViewportSize(
            { ImGui::GetContentRegionAvail().x, dialogChangedSize_.y - heightTakenByOtherUIElements } );
        stagingWidget->drawWidgetContent( readOnly_ );
    }
}

void StagingPlugin::drawResetButton_()
{
    const float menuScaling = MR::UI::scale();

    // a width of 0 fits the button to its caption, which a translation makes longer
    const MR::Vector2f resetButtonSize{ 0.f, 32 * menuScaling };
    const auto resetLabel = s_tr( "Reset" ) + "##StagingPlugin";
    if ( SI::UI::button( SI::UI::ButtonType::Destructive, resetLabel.c_str(), resetButtonSize ) )
    {
        const auto& activeJawPair = DataModel::getActiveJawPair();
        if ( !activeJawPair )
        {
            Logs::error( "Failed to find jaw pair for staging" );
            return;
        }

        const DentalBitset changedIds = DataModel::getTeethIds( activeJawPair, activeJawType_ );
        SCOPED_HISTORY( _t( "Apply Strategy" ) );

        MR::AppendHistory<SI::HistoryActions::StagesAndTeethStagesChanged>( changedIds );
        MR::AppendHistory<SI::HistoryActions::IPRChanged>(); // the strategy rearranges the IPR of the jaw

        StagingStrategies::CommonStrategyParams simpleStrategyParam;
        StagingStrategies::applySimpleStrategy( activeJawPair, activeJawType_, simpleStrategyParam );

        SI::HistoryActions::correctExtractedOnStageTeethStatusWithHistory(
            DataModel::getActiveJawPair(), DataModel::StageController::instance().getFinal().index );

        const DentalBitset allPonticIds = DataModel::getTeethIds(
            DataModel::getActiveJawPair(), JawType::Unknown, DataModel::ExactToothType::Pontic );
        PonticPositioner::resetOrphanedPontics( allPonticIds );

        EventDataTeethChanged eventData{ changedIds };
        DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );

        update3dPathWidgets_();
    }
}

void StagingPlugin::drawPonticsVisibilityButton_()
{
    const float menuScaling = MR::UI::scale();

    const MR::Vector2f ponticsButtonSize{ 0.f, 32 * menuScaling }; // fitted to the caption
    const auto ponticsLabel = s_tr( "Pontics" ) + "##StagingPlugin";
    if ( SI::UI::pushButton(
             SI::UI::ButtonType::Option, ponticsLabel.c_str(), ponticsButtonSize, ponticKeyframesVisible_,
             _tr( "Show/hide pontic keyframes in the table" ) ) )
    {
        if ( auto stagingWidget = StagingWidget::instance() )
        {
            stagingWidget->setPonticKeyframesVisible_( ponticKeyframesVisible_ );
        }
    }
}

void StagingPlugin::drawIprAdjustButton_()
{
    const float menuScaling = MR::UI::scale();

    const MR::Vector2f adjustIprButtonSize{ 0.f, 32 * menuScaling }; // fitted to the caption
    const auto adjustIprLabel = s_tr( "Adjust IPR" ) + "##StagingPlugin";
    if ( SI::UI::button(
             SI::UI::ButtonType::Option, adjustIprLabel.c_str(), adjustIprButtonSize,
             _tr( "Move IPR to stages where teeth intersections start" ) ) )
    {
        moveIprToIntersectionStages_();
        if ( const auto iprPlugin = IPRValuesPlugin::instance() )
        {
            iprPlugin->enable( true );
        }
    }
}

// Laid out like the strategy row above it: the control on the left, the button on the right edge, half the row wide.
void StagingPlugin::drawResolveCollisionsButton_()
{
    const float menuScaling = MR::UI::scale();
    // the button follows the slider and its caption, as wide as its own caption
    const auto resolveLabel = s_tr( "Resolve Collisions" ) + "##StagingPlugin";
    const MR::Vector2f resolveButtonSize{ 0.f, 32 * menuScaling };
    const float rowStartY = ImGui::GetCursorPosY();

    // the slider is shorter than the button next to it, so it is put on the button's centre line
    ImGui::SetCursorPosY( rowStartY + 0.5f * ( resolveButtonSize.y - SI::UI::cSliderHeight * menuScaling ) );
    // as wide as the design has it; ImGui draws its label to the right of the frame
    ImGui::SetNextItemWidth( 180.f * menuScaling );
    const auto extraStagesLabel = s_tr( "Extra Stages" ) + "##StagingPlugin";
    SI::UI::slider( extraStagesLabel.c_str(), StagingCollisionResolve::sessionResolveParams().maxExtraStages, 0, 15 );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "How many stages the resolve may add to the treatment plan to clear collisions" ) );

    ImGui::SameLine();
    ImGui::SetCursorPosY( rowStartY );
    if ( SI::UI::button(
             SI::UI::ButtonType::Tertiary, resolveLabel.c_str(), resolveButtonSize,
             _tr( "Slow down teeth that run into their neighbours until the stages are free of collisions" ) ) )
    {
        resolveCollisions_();
    }
}

void StagingPlugin::resolveCollisions_( const StagingCollisionResolve::IPRReliefPlan* reliefPlan )
{
    const auto activeJawPair = DataModel::getActiveJawPair();
    if ( !activeJawPair )
    {
        Logs::error( "Failed to find jaw pair for collision resolve" );
        return;
    }
    // ProgressBar::order* on a busy bar move-assigns a running std::thread -> std::terminate
    if ( MR::ProgressBar::isOrdered() )
    {
        return;
    }

    // only the jaw on screen is resolved: the other one is hidden and is not what the doctor is working on
    const DentalBitset changedIds = DataModel::getTeethIds( activeJawPair, activeJawType_ );
    // the run rewrites the stages from a worker thread, so what undo restores is recorded before it starts
    const auto history = std::make_shared<MR::CombinedHistoryAction>(
        _t( "Resolve Collisions" ),
        std::vector<std::shared_ptr<MR::HistoryAction>>{
            std::make_shared<SI::HistoryActions::StagesAndTeethStagesChanged>( changedIds ),
            std::make_shared<SI::HistoryActions::IPRChanged>() } );

    appliedReliefPlan_ = reliefPlan ? *reliefPlan : StagingCollisionResolve::IPRReliefPlan{};
    auto params = StagingCollisionResolve::sessionResolveParams();
    params.jawType = activeJawType_;

    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Resolve Collisions" ),
        [this, activeJawPair, changedIds, history, params, relief = appliedReliefPlan_,
         addingIPR = reliefPlan != nullptr]() -> std::function<void()>
        {
            // the run rewrites IPR many times, and its subscribers redraw the scene, which this thread may not do
            const TeethIPRUtils::ScopedIPRSignalBlock iprSignalBlock;
            const auto report = addingIPR ? StagingCollisionResolve::resolveWithAddedIPR(
                                                activeJawPair, params, relief, sResolveProgressCallback() )
                                          : StagingCollisionResolve::resolveStageCollisionsBestOfThree(
                                                activeJawPair, params, sResolveProgressCallback() );
            return [report, changedIds, history, this]()
            {
                finishResolveCollisions_( report, changedIds, history );
            };
        } );
}

void StagingPlugin::finishResolveCollisions_(
    const StagingCollisionResolve::ResolveReport& report, const DentalBitset& changedIds,
    const std::shared_ptr<MR::CombinedHistoryAction>& history )
{
    EventDataTeethChanged eventData{ changedIds };
    DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
    // the run held this one back while it was on the worker thread
    DataModel::signal()( { Event::Type::IPR_Changed, &eventData } );
    update3dPathWidgets_();

    if ( report.canceled )
    {
        Logs::info( "Resolve Collisions: canceled, the treatment plan is left as it was" );
        return;
    }

    if ( report.skippedOnInitialPosition )
    {
        Logs::warn(
            "Resolve Collisions: skipped, {} colliding pairs in the initial position (deepest {:.3f} mm)",
            report.initialPositionCollisions.size(), report.maxInitialPositionDepth() );
        MR::pushNotification(
            { .text = fmt::format(
                  f_tr(
                      "Collision resolve skipped: the initial position has {} overlapping contacts, deepest {:.2f} mm. "
                      "Staging cannot separate teeth that already overlap before any movement." ),
                  report.initialPositionCollisions.size(), report.maxInitialPositionDepth() ),
              .type = MR::NotificationType::Warning } );
        return;
    }

    if ( report.skippedOnFinalPosition )
    {
        Logs::warn(
            "Resolve Collisions: skipped, {} colliding pairs in the final position (deepest {:.3f} mm)",
            report.finalPositionCollisions.size(), report.maxFinalPositionDepth() );
        MR::pushNotification(
            { .text = fmt::format(
                  f_tr(
                      "Collision resolve skipped: the final position has {} overlapping contacts, deepest {:.2f} mm. "
                      "Staging cannot separate teeth that already overlap where they are driven to." ),
                  report.finalPositionCollisions.size(), report.maxFinalPositionDepth() ),
              .type = MR::NotificationType::Warning } );
        return;
    }

    Logs::info(
        "Resolve Collisions: {} -> {} problem teeth, max depth {:.3f} -> {:.3f} mm, {} stages added, kept {}",
        report.problemToothCountBefore, report.problemToothCountAfter, report.maxDepthBefore, report.maxDepthAfter,
        report.addedStageCount, StagingCollisionResolve::toString( report.winner ) );

    if ( report.problemToothCountAfter > 0 )
    {
        askToKeepPartialResolve_( report, changedIds, history );
        return;
    }
    keepResolveCollisions_( history );
}

// The result stays on screen while the question is asked, so the doctor decides on what they can actually see.
void StagingPlugin::askToKeepPartialResolve_(
    const StagingCollisionResolve::ResolveReport& report, const DentalBitset& changedIds,
    const std::shared_ptr<MR::CombinedHistoryAction>& history )
{
    const auto& params = StagingCollisionResolve::sessionResolveParams();
    const auto reliefPlan = StagingCollisionResolve::planIPRRelief(
        DataModel::getActiveJawPair(), report.unresolved, params.maxIPRPerContact, params.iprStep );
    // one press of Add IPR is the whole of it: the run behind it repeats itself as far as the allowance goes
    const bool iprAlreadyAdded = !appliedReliefPlan_.steps.empty();

    const auto declineResolve = [this, history, changedIds]
    {
        revertResolveCollisions_( history, changedIds );
        Logs::info( "Resolve Collisions: result declined, the treatment plan is left as it was" );
    };
    const auto keep = [this, history]
    {
        keepResolveCollisions_( history );
    };

    HelpersUI::ModalDialogData dialog{
        .name = s_tr( "Resolve Collisions" ),
        .texts = sPartialResolveTexts( report, reliefPlan, iprAlreadyAdded ),
        .cancelCallback = declineResolve };
    if ( reliefPlan.steps.empty() || iprAlreadyAdded )
    {
        dialog.dialogType = HelpersUI::ModalDialogType::YesNo;
        dialog.okYesCallback = keep;
        dialog.noCallback = declineResolve;
        dialog.yesButtonName = s_tr( "Keep result" );
        dialog.noButtonName = s_tr( "Cancel" );
    }
    else
    {
        dialog.dialogType = HelpersUI::ModalDialogType::YesNoCancel;
        dialog.okYesCallback = [this, reliefPlan, changedIds, history]
        {
            addIPRAndResolveAgain_( reliefPlan, changedIds, history );
        };
        dialog.noCallback = keep;
        dialog.yesButtonName = s_tr( "Add IPR" );
        dialog.noButtonName = s_tr( "Keep result" );
    }
    HelpersUI::ImGuiShowModalDialog( dialog );
}

// The IPR may make the first run's timing unnecessary, so the plan goes back to the strategy's and is resolved anew.
void StagingPlugin::addIPRAndResolveAgain_(
    const StagingCollisionResolve::IPRReliefPlan& reliefPlan, const DentalBitset& changedIds,
    const std::shared_ptr<MR::CombinedHistoryAction>& history )
{
    revertResolveCollisions_( history, changedIds );
    Logs::info(
        "Resolve Collisions: adding {:.2f} mm of IPR over {} contacts and resolving again from the strategy plan",
        reliefPlan.totalValue, reliefPlan.steps.size() );
    resolveCollisions_( &reliefPlan );
}

void StagingPlugin::keepResolveCollisions_( const std::shared_ptr<MR::CombinedHistoryAction>& history )
{
    MR::AppendHistory( history );
}

void StagingPlugin::revertResolveCollisions_(
    const std::shared_ptr<MR::CombinedHistoryAction>& history, const DentalBitset& changedIds )
{
    // recorded before the run, the action swaps what it holds with what is there, so undoing it puts the plan back
    history->action( MR::HistoryAction::Type::Undo );

    EventDataTeethChanged eventData{ changedIds };
    DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
    DataModel::signal()( { Event::Type::IPR_Changed, &eventData } );
    update3dPathWidgets_();
}

void StagingPlugin::moveIprToIntersectionStages_()
{
    auto activeJawPair = DataModel::getActiveJawPair();
    if ( !activeJawPair )
    {
        Logs::error( "Failed to find jaw pair for empty stage creation" );
        return;
    }

    const auto iprData = TeethIPRUtils::getIPRForJaw( *activeJawPair, activeJawType_ );

    std::map<DataModel::ToothPairId, int> stagesToMoveIprValues;
    for ( const auto& [toothPair, iprByStages] : iprData )
    {
        const auto tooth = DataModel::getTooth( activeJawPair, toothPair.toothId );
        const auto nextTooth = DataModel::getTooth( activeJawPair, toothPair.nextToothId );

        const auto& stageController = DataModel::StageController::instance();
        for ( int stageIndex = 0; stageIndex < stageController.count(); ++stageIndex )
        {
            const MR::AffineXf3f toothXf = calcToothStageTransform( tooth, stageIndex );
            const MR::AffineXf3f nextToothXf = calcToothStageTransform( nextTooth, stageIndex );
            auto contact = TeethContacts::ContactMeasurer::ofGeometry()( tooth, nextTooth, toothXf, nextToothXf );

            if ( contact && contact->distance < MLHelpers::getConfig<float, "clinical.ValidIPContactLevel">() )
            {
                stagesToMoveIprValues[toothPair] = stageIndex;

                Logs::info(
                    "Auto-move ipr between teeth {} and {} to stage {}", toothPair.toothId.fdi(),
                    toothPair.nextToothId.fdi(), stageIndex );
                break;
            }
        }
    }

    for ( const auto& [toothPair, targetStage] : stagesToMoveIprValues )
    {
        // TODO: support multiple IPRs
        const auto maybeIPR = TeethIPRUtils::getFirstIPRValue( *activeJawPair, toothPair );
        if ( maybeIPR.has_value() )
        {
            const DataModel::TeethIPR teethIPR = maybeIPR.value();
            TeethIPRUtils::removeTeethIPR( *activeJawPair, toothPair, teethIPR.stageNumber );
            TeethIPRUtils::setTeethIPR( teethIPR.iprValue, *activeJawPair, toothPair, targetStage );
        }
    }
}

void StagingPlugin::drawMovementVisualisationButtons_()
{
    const MR::Vector2f buttonSize = { style()->buttonWidth(), style()->buttonHeight() };
    // the svg button takes scaled px, where the png one scaled them itself
    const float iconSide = scaleScreenPoint( style()->iconSize() );
    const MR::Vector2f iconSize = { iconSide, iconSide };

    // Option, as the other switches of the dialog: selected while what it shows is on
    {
        const auto showTrajectoriesLabel = s_tr( "Show Trajectories" ) + "##StagingPlugin";
        // the svg button only reports the click, where the png one flipped the state itself
        if ( SI::UI::buttonIconicSvg(
                 SI::UI::ButtonType::Option, cTrajectoriesIcon, iconSize, showTrajectoriesLabel.c_str(), buttonSize,
                 _tr( "Visualize the movement path of each tooth across steps." ), nullptr,
                 ImGuiHelpers::IconVAlign::Center, ImGuiKey_None, false, teethPathVisualEnabled_ ) )
        {
            teethPathVisualEnabled_ = !teethPathVisualEnabled_;
            teethPathVisualEnabled_ ? teethPathWidget_.enable() : teethPathWidget_.disable();
        }
    }

    ImGui::SameLine();

    {
        const auto showVelocityVectorsLabel = s_tr( "Show Velocity Vectors" ) + "##StagingPlugin";
        if ( SI::UI::buttonIconicSvg(
                 SI::UI::ButtonType::Option, cVelocityVectorsIcon, iconSize, showVelocityVectorsLabel.c_str(),
                 buttonSize, _tr( "Display directional arrows showing the speed and direction of tooth movement." ),
                 nullptr, ImGuiHelpers::IconVAlign::Center, ImGuiKey_None, false, velocityVectorsEnabled_ ) )
        {
            velocityVectorsEnabled_ = !velocityVectorsEnabled_;
            velocityVectorsEnabled_ ? velocityVectorsWidget_.enable() : velocityVectorsWidget_.disable();
        }
    }
}

void StagingPlugin::drawStagingResetWarning_()
{
    if ( !stagingMaybeNeeded_ )
        return;

    const auto continueShow = HelpersUI::ImGuiDrawModalDialog( {
        .dialogType = HelpersUI::ModalDialogType::Info,
        .name = s_tr( " Warning!" ),
        .texts = { { s_tr( "Final position was changed. Staging reset may be required" ) } },
    } );

    if ( !continueShow )
    {
        stagingMaybeNeeded_ = false;
    }
}

float StagingPlugin::calcUIHeightExceptScrollableTable_( const StagingWidget* stagingWidget, const float heightAbove )
{
    float totalHeight = heightAbove;

    const float spacing = ImGui::GetStyle().ItemSpacing.y;

    totalHeight += spacing;

    // all elements inside staging widget except table cells
    totalHeight += stagingWidget->calcHeightOfNonCanvasUI() + spacing;

    // the row of Reset and the switches over the table, as tall as the taller of the two
    totalHeight += std::max( style()->buttonHeight(), scaleScreenPoint( cVisibilitySwitchSizeUnscaled ) ) + spacing;

    // trajectories buttons, drawn by the full form only
    if ( fullInterface_ )
        totalHeight += style()->buttonHeight() + spacing;

    return totalHeight;
}

std::shared_ptr<StagingDialogStyle> StagingPlugin::style()
{
    return std::dynamic_pointer_cast<StagingDialogStyle>( style_ );
}

void StagingPlugin::applySimpleStagingToBothJaws_( const bool writeHistory )
{
    const auto& activeJawPair = DataModel::getActiveJawPair();
    if ( !activeJawPair )
    {
        Logs::error( "Failed to find jaw pair for staging" );
        return;
    }

    const DentalBitset changedIds = DataModel::getTeethIds( activeJawPair );
    static const auto taskApply = []( const bool writeHistory )
    {
        const auto& activeJawPair = DataModel::getActiveJawPair();
        StagingStrategies::CommonStrategyParams simpleStrategyParam;
        StagingStrategies::applySimpleStrategy( activeJawPair, JawType::Upper, simpleStrategyParam );
        StagingStrategies::applySimpleStrategy( activeJawPair, JawType::Lower, simpleStrategyParam );

        const int finalStageIdx = DataModel::StageController::instance().getFinal().index;
        if ( writeHistory )
            SI::HistoryActions::correctExtractedOnStageTeethStatusWithHistory( activeJawPair, finalStageIdx );
        else
            ToothChartUtils::correctExtractedOnStageTeethStatus( activeJawPair, finalStageIdx );
    };
    if ( writeHistory )
    {
        SCOPED_HISTORY( _t( "Apply Strategy" ) );
        MR::AppendHistory<SI::HistoryActions::StagesAndTeethStagesChanged>( changedIds );
        MR::AppendHistory<SI::HistoryActions::IPRChanged>(); // the strategy rearranges the IPR of the jaw
        taskApply( writeHistory );
    }
    else
        taskApply( writeHistory );

    EventDataTeethChanged eventData{ changedIds };
    DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );

    update3dPathWidgets_();
}

void StagingPlugin::update3dPathWidgets_()
{
    if ( teethPathVisualEnabled_ )
    {
        teethPathWidget_.disable();
        teethPathWidget_.enable();
    }

    if ( velocityVectorsEnabled_ )
    {
        velocityVectorsWidget_.disable();
        velocityVectorsWidget_.enable();
    }
}

void StagingPlugin::createDialogStyle_()
{
    style_ = std::make_unique<StagingDialogStyle>();
}

bool StagingPlugin::onSmilePluginEnable_()
{
    AppState::setWorkflowMode( AppState::WorkflowMode::Staging );
    setActiveJaw( ActiveJaw::jaw() );

    checkBoxEraseExportData_ = true;
    updateDialogSizeNeeded_ = true;
    updateDialogSizeConstraintsNeeded_ = true;

    loadConfigParameters_();

    dialogChangedSize_.x = style_->dialogWidth();

    setupMRS_();

    if ( teethPathVisualEnabled_ )
    {
        teethPathWidget_.enable();
    }

    if ( velocityVectorsEnabled_ )
    {
        velocityVectorsWidget_.enable();
    }

    // which contacts IP Contacts show here, and the coloring without a jaw switcher of its own, go with the mode:
    // AppStatePlugin sets them, by technical.WorkflowModes.Staging

    if ( const auto jawPair = DataModel::getActiveJawPair();
         !jawPair->isRevisionLocked() && Workflow::Staging::isStagingRequired( jawPair ) )
    {
        applySimpleStagingToBothJaws_( false /*writeHistory*/ );
    }

    // while dialog is open, it is who stages for a walk over path
    if ( const auto step = sStagingStep() )
        step->setStartWork( [this]() { applySimpleStagingToBothJaws_( false /*writeHistory*/ ); } );

    if ( auto stagingWidget = StagingWidget::instance() )
    {
        stagingWidget->enable( true );
    }

    setIprAndToothPathVisible_(); // turn all visible on plugin start

    // Bite jump stage, when there is one, keeps final teeth
    (void)DataModel::StageController::instance().switchToFinal( true ); // TODO: process potential error

    return true;
}

bool StagingPlugin::onSmilePluginDisable_()
{
    AppState::resetWorkflowMode();

    // closed dialog stages for nobody
    if ( const auto step = sStagingStep() )
        step->setStartWork( {} );

    disableCompassTooltip_ = {};

    resetMRS_();
    setIprAndToothPathVisible_(); // turn all visible on leaving plugin (just in case)

    if ( auto stagingWidget = StagingWidget::instance() )
    {
        stagingWidget->enable( false );
    }

    teethPathWidget_.disable();
    velocityVectorsWidget_.disable();

    return true;
}

Workflow::IWorkflowState::Work StagingPlugin::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto step = sStagingStep();
    return step && isAvailable() ? step->hasWork( jawPair ) : IWorkflowState::Work{};
}

void StagingPlugin::setIprAndToothPathVisible_()
{
    iprVisible_ = true;
    toothPathsVisible_ = true;
    ponticKeyframesVisible_ = true;
    if ( auto stagingWidget = StagingWidget::instance() )
    {
        stagingWidget->setToothPathsVisible_( true );
        stagingWidget->setIprVisible_( true );
        stagingWidget->setPonticKeyframesVisible_( true );
    }
}

void StagingPlugin::setupMRS_()
{
    compassPlugin_ = ExperimentalCompassPlugin::instance();
    if ( !compassPlugin_ )
        return;

    ExperimentalCompassPlugin::SetupObject object;
    object.pick = [this]( const std::shared_ptr<MR::Object>& obj )
    {
        if ( !disableCompassTooltip_.empty() )
            return false;
        if ( const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
        {
            if ( tooth->getToothID().isPontic() )
            {
                // SP:: Separate (ExperimentalCompassPlugin::SetupObject) object
                // responsible for pontic registration. See PonticSetupPlugin.
                return false;
            }
            const auto& jawPair = DataModel::getActiveJawPair();
            if ( tooth == DataModel::getTooth( jawPair, tooth->getToothID() ) )
            {
                if ( DataModel::StageController::instance().isInitialActive() )
                {
                    disableCompassTooltip_ = s_tr( "Initial stage edit forbidden" );
                    return false;
                }

                const auto activeStageIndex = DataModel::getActiveStageIndex();
                const auto toothFinalStageIndex = tooth->getStages().getFinalStageIndex();

                if ( !DataModel::isToothMovable( jawPair, tooth->getToothID() ) )
                {
                    if ( const auto extractionStage = getToothExtractionStage( jawPair, tooth->getToothID() ) )
                        disableCompassTooltip_ =
                            ToothStatusLabels::name( ToothChartStatus::Extracted, extractionStage );
                    else
                        disableCompassTooltip_ = ToothStatusLabels::name( DataModel::getToothStatus( tooth ) );
                    return false;
                }

                // we can move tooth only before his final stage ( we don't support overcorrection transforms now)
                if ( activeStageIndex >= toothFinalStageIndex )
                {
                    disableCompassTooltip_ = fmt::format(
                        f_tr( "Can't be edited after or on tooth final position: {}" ), toothFinalStageIndex );
                    return false;
                }

                return true;
            }
        }
        return false;
    };
    object.keepControlsOrientationCallback = []( const std::shared_ptr<MR::Object>& obj )
    {
        return obj->asType<DataModel::Tooth>() && !TeethTransforms::axesTurnWithTooth( ToothAxes::get() );
    };
    object.setupCompassCallback = []( std::shared_ptr<MR::Object> obj, MR::Box3f& box, MR::AffineXf3f& xf )
    {
        if ( const auto toothObj = obj->asType<DataModel::Tooth>() )
        {
            xf = TeethTransforms::getToothCompassXf(
                DataModel::getJawPairFromChild( obj ), *toothObj, ToothAxes::get() );
            MR::Vector3f size = box.size();
            box.min = MR::Vector3f{} - size / 2.f;
            box.max = box.min + size;
        }
    };
    object.setupCompassScalingAllowedCallback = []( std::shared_ptr<MR::Object> obj )
    {
        const auto dental = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( obj );
        return dental && dental->allowsScalingXf();
    };
    object.historyEnabled = false;
    registeredCompassObject_ = compassPlugin_->registerObject( object );

    compassConnection_ = compassPlugin_->signal.connect(
        [this]( const CompassEvent& event )
        {
            const auto data = (const CompassEventData*)event.data();
            if ( !data || !data->picked || data->picked.key != registeredCompassObject_ )
                return;

            const auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( data->picked.obj );
            if ( !toothObj )
                return;

            if ( event.type() == CompassEvent::Type::EndModify )
            {
                DentalBitset teethIds;
                teethIds.insert( toothObj->getToothID() );

                const auto& alsoModifiedObjects =
                    ( (const CompassEventEndModifyData*)event.data() )->alsoModifiedObjects;
                for ( auto& alsoModifiedObj : alsoModifiedObjects )
                {
                    if ( auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( alsoModifiedObj ) )
                        teethIds.insert( tooth->getToothID() );
                }
                if ( !teethIds.empty() )
                {
                    updateTeethXf( teethIds );
                }
            }
        } );
}

void StagingPlugin::resetMRS_()
{
    if ( !compassPlugin_ )
        return;

    compassConnection_.disconnect();
    compassPlugin_->unregisterObject( registeredCompassObject_ );
    if ( !compassPlugin_->isAvailable() )
        compassPlugin_->enable( false );
}

void StagingPlugin::preDraw_()
{
    if ( !disableCompassTooltip_.empty() )
    {
        HelpersUI::WithStyle styleGuard( "InfoTooltip" );
        ImGui::SetNextWindowPos( ImGui::GetMousePos(), ImGuiCond_Always );

        ImGui::BeginTooltip();
        ImGuiHelpers::drawPseudoHTMLText( disableCompassTooltip_.c_str(), 400.f );
        ImGui::EndTooltip();
    }
}

bool StagingPlugin::onMouseMove_( int, int )
{
    disableCompassTooltip_ = {};
    return false;
}

MR_REGISTER_RIBBON_ITEM( StagingPlugin );
