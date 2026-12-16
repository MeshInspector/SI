#include "FinalPosPlugin.h"

#include "CustomMRVolumeRenderingPlugin.h"
#include "ExportLazyPlugin.h"
#include "FinalPosPredictionUtils.h"
#include "TeethArchShapeWidget.h"

#include "SmileInspectorCommonPlugins/AnimationPlugin.h"
#include "SmileInspectorCommonPlugins/AppStatePlugin.h"
#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "SmileInspectorCommonPlugins/HistoryActions.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/PredefinedViewWidget.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/StagePlayerPlugin.h"
#include "SmileInspectorCommonPlugins/TeethMovementTableWidget.h"
#include "SmileInspectorCommonPlugins/ToothAxes.h"
#include "SmileInspectorCommonPlugins/ToothChartPlugin.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/DentalMaterials.h"
#include "SmileInspectorBasicUtils/PlatformUI.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/ml/FinalPosMlExport.h"
#include "DataModelUtils/ToothChartUtils.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"
#include "DataModelUtils/WebServices/WebRequestFuture.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "DentalGeometry/CreateArch.h"
#include "DentalGeometry/IPContactsRedistribution.h"
#include "DentalGeometry/RedesignArchForm.h"
#include "DentalGeometry/TeethContacts.h"
#include "DentalGeometry/TeethPositioning.h"

#include "DataModel/Arch.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/JawPair.h"
#include "DataModel/MlBasis.h"
#include "DataModel/TeethTransforms.h"
#include "DataModel/ToothStagesUtils.h"

#include "Geometry/ArchFormOffset.h"
#include "Geometry/DentalMeshGeometryUtils.h"

#include "Utils/FileIO.h"
#include "Utils/RandomUtils.h"
#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRBase64.h"
#include "MRMesh/MRCombinedHistoryAction.h"
#include "MRMesh/MRPointsSave.h"
#include "MRMesh/MRStringConvert.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRMesh/MRZip.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRWebRequest.h"

#include <fmt/format.h>
#include <fmt/ranges.h>
#include <json/value.h>
#include <json/writer.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <thread>

namespace
{

FinalPosPlugin* sInstance{ nullptr };

// reversed: lower teeth go from left quadrant in bitset, tooth chart draws them from right one, as upper
std::string sJoinedToothNames( const DentalBitset& teeth, const bool reversed = false )
{
    std::vector<std::string> toothNames;
    for ( const auto toothId : teeth )
        toothNames.push_back( toString( toothId ) );
    if ( reversed )
        std::ranges::reverse( toothNames );
    return fmt::format( "{}", fmt::join( toothNames, ", " ) );
}

void sAddUnfittedTeethText(
    std::vector<std::string>& texts, const DentalBitset& teeth, const std::string_view logReason,
    const std::string& translatedFormat )
{
    if ( teeth.empty() )
        return;
    const auto toothNames = sJoinedToothNames( teeth );
    Logs::warn( "Redesign arch: the gaps could not be set for teeth {}: {}", toothNames, logReason );
    texts.push_back( fmt::format( fmt::runtime( translatedFormat ), toothNames ) );
}

// just for debug purposes for send cases to MeshLib
void sSelectCrowns()
{
    for ( std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( DataModel::getActiveJawPair() ) )
    {
        const auto& crown = tooth->getCrownFaces();
        if ( crown && crown->count() > 0 )
            tooth->selectFaces( *crown );
    }
}

// The square of the design a region button is drawn in, and the icons that stand in them
constexpr float cToolsRegionButtonSize = 28.f;
// Mark of pick no preset answers
constexpr char cToolsRegionChartIcon[] = "teeth_region_chart.svg";
// The mark of the note beside Fit within limits when a tooth is out of bounds, the warning of the design; when none
// is, the note shows the info mark, SI::UI::cInfoIcon
constexpr char cPastLimitsIcon[] = "warning.svg";
// The accent a picked tooth is marked with here, on its number and so on its outline
constexpr char cToolsRegionChartStyle[] = "FinalPosToolsRegionChart";

// The icons of the grid, as the design draws them; those of the arch tools, translate, align, shape and the arch and
// angulation pair, come from TeethArchShapeWidget.h
constexpr char cSpaceEvenlyIcon[] = "space_evenly.svg";
constexpr char cContactDistanceIcon[] = "contact_distance.svg";
constexpr char cExpandArchIcon[] = "expand_arch.svg";
constexpr char cShrinkArchIcon[] = "shrink_arch.svg";

// A slider of the settings, as the design measures it: its caption stands to the right of it, and the
// rest of the row is what the caption is written in
constexpr float cSettingsSliderWidth = 180.f;
// and the ones of the other two tabs
// "Equal" among the presets of the interproximal spacing: the only one the contact distance applies to,
// and the designs of a case are the ones that follow it
constexpr int cEqualPresetGapsIndex = 0;
constexpr size_t cSpecialPresetGapsFirst = cEqualPresetGapsIndex + 1;

// The teeth of the jaws the application works on: everything outside them is no one's to pick, so it
// carries neither the ground of a preset nor a click
DentalBitset sActiveJawsTeeth()
{
    const auto choice = ActiveJaw::get();
    if ( choice == ActiveJaw::Choice::Both )
        return DentalBitset::Presets::allTeeth();
    return ActiveJaw::toJawType( choice ) == JawType::Upper ? DentalBitset::Presets::upperTeeth()
                                                            : DentalBitset::Presets::lowerTeeth();
}

std::vector<std::pair<JawType, std::shared_ptr<DataModel::Arch>>> sArchesOfTeeth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& teethIds )
{
    std::vector<std::pair<JawType, std::shared_ptr<DataModel::Arch>>> arches;
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( ( teethIds & DentalBitset::Presets::jawTeeth( jawType ) ).empty() )
            continue;
        if ( auto arch = DataModel::getArch( jawPair, jawType ); arch && arch->getArchForm() )
            arches.emplace_back( jawType, std::move( arch ) );
    }
    return arches;
}

// The offset the arch keeps is the user's and only its base is laid anew
void sLayArchThroughTeeth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const std::shared_ptr<DataModel::Arch>& arch, const int stageIndex )
{
    if ( auto baseArch =
             TeethArch::getArchForm( jawPair, jawType, DataModel::getTeeth( jawPair, jawType ), stageIndex ) )
        arch->setArchForm( replaceBaseArch( arch->getArchForm(), baseArch ) );
}

// The median and not the farthest: one tooth out of the row stands off a sound arch too
float sMedianToothDistanceToArch(
    const IArchForm& archForm, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const int stageIndex )
{
    std::vector<float> toothDistances;
    for ( const auto& tooth : teeth )
    {
        const auto toothPos = DataModel::calcToothStageTransform( *tooth, stageIndex )( ( *tooth )->getOrigin() );
        toothDistances.push_back( ( archForm( archForm.getClosestPoint( toothPos ) ) - toothPos ).length() );
    }
    if ( toothDistances.empty() )
        return 0.0f;
    const auto median = toothDistances.begin() + toothDistances.size() / 2;
    std::nth_element( toothDistances.begin(), median, toothDistances.end() );
    return *median;
}

void sRebuildArchesAwayFromTeeth( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const int finalStageIndex = DataModel::StageController::instance().getFinal().index;
    const float maxDistance = MLHelpers::getConfig<float, "technical.ArchDesign.maxToothToArchDistance">();
    for ( const auto jawType : DataModel::getJawTypes( jawPair ) )
    {
        const auto arch = DataModel::getArch( jawPair, jawType );
        if ( !arch || !arch->getArchForm() )
            continue;
        const float medianDistance = sMedianToothDistanceToArch(
            *baseArchOf( arch->getArchForm() ), DataModel::getTeeth( jawPair, jawType ), finalStageIndex );
        if ( medianDistance <= maxDistance )
            continue;
        Logs::warn(
            "The {} arch stands {:.1f} mm away from the teeth; it is laid anew through them",
            magic_enum::enum_name( jawType ), medianDistance );
        sLayArchThroughTeeth( jawPair, jawType, arch, finalStageIndex );
    }
}

std::string sToolsRegionIcon( const ToolsRegionPreset preset )
{
    switch ( preset )
    {
    case ToolsRegionPreset::All:
        return "teeth_region_all.svg";
    case ToolsRegionPreset::Front:
        return "teeth_region_front.svg";
    case ToolsRegionPreset::Left:
        return "teeth_region_left.svg";
    case ToolsRegionPreset::Right:
        return "teeth_region_right.svg";
    }
    MLHelpers::fatalError( "Unknown tools region preset" );
}

// What the line above the row calls this part of the arch
std::string sToolsRegionName( const ToolsRegionPreset preset )
{
    switch ( preset )
    {
    case ToolsRegionPreset::All:
        return s_tr( "all" );
    case ToolsRegionPreset::Front:
        return s_tr( "front" );
    case ToolsRegionPreset::Left:
        return s_tr( "left" );
    case ToolsRegionPreset::Right:
        return s_tr( "right" );
    }
    MLHelpers::fatalError( "Unknown tools region preset" );
}

DentalBitset sToolsRegionPresetTeeth( const ToolsRegionPreset preset )
{
    // The parts the design names are the sets the dental bitset already knows: anterior is the 3:3 of
    // the canines inwards, and posterior with a side is that side from the fourth tooth outwards
    switch ( preset )
    {
    case ToolsRegionPreset::All:
        return DentalBitset::Presets::allTeeth();
    case ToolsRegionPreset::Front:
        return DentalBitset::Presets::anteriorTeeth();
    case ToolsRegionPreset::Left:
        return DentalBitset::Presets::leftTeeth() & DentalBitset::Presets::posteriorTeeth();
    case ToolsRegionPreset::Right:
        return DentalBitset::Presets::rightTeeth() & DentalBitset::Presets::posteriorTeeth();
    }
    MLHelpers::fatalError( "Unknown tools region preset" );
}

std::string sToolsRegionTooltip( const ToolsRegionPreset preset )
{
    switch ( preset )
    {
    case ToolsRegionPreset::All:
        return s_tr( "The tools work on every tooth." );
    case ToolsRegionPreset::Front:
        return s_tr( "The tools work on the front teeth, from canine to canine." );
    case ToolsRegionPreset::Left:
        return s_tr( "The tools work on the left quadrants, from the first premolar back." );
    case ToolsRegionPreset::Right:
        return s_tr( "The tools work on the right quadrants, from the first premolar back." );
    }
    MLHelpers::fatalError( "Unknown tools region preset" );
}

// The jaws of a list, named as the design names them
std::string sJawsName( const std::vector<JawType>& jawTypes )
{
    if ( jawTypes.size() > 1 )
        return SI::UI::jawChoiceName( ActiveJaw::Choice::Both );
    if ( jawTypes.empty() )
        return s_tr( "neither jaw" );
    return SI::UI::jawChoiceName( ActiveJaw::toChoice( jawTypes.front() ) );
}

// Whole sentences per jaw: the case of the jaw's name differs from one language to another
std::string sDesignForOtherJawNote( const std::string& designName, const JawType jawType )
{
    std::string note;
    switch ( jawType )
    {
    case JawType::Upper:
        note = fmt::format( f_tr( "{} is a design for the upper jaw: switch to it to apply." ), designName );
        break;
    case JawType::Lower:
        note = fmt::format( f_tr( "{} is a design for the lower jaw: switch to it to apply." ), designName );
        break;
    case JawType::Unknown:
        note = fmt::format( f_tr( "{} has nothing for the jaws of this case." ), designName );
        break;
    }
    return note;
}

// The widest of the captions, measured in the font a button writes them in: a column of a grid is as
// wide as the longest of what stands in it, and which one that is the locale decides
std::string sWidestCaption( const std::vector<std::string>& captions )
{
    HelpersUI::WithStyle buttonStyle( "ButtonBaseStyle" );
    std::string widest;
    float widestWidth = 0.f;
    for ( const auto& caption : captions )
    {
        if ( const float width = ImGui::CalcTextSize( caption.c_str() ).x; width > widestWidth )
        {
            widestWidth = width;
            widest = caption;
        }
    }
    return widest;
}

} // namespace

class ArchDesignActionFinePos : public FinalPosTools::HistoryActionFinePos
{
public:
    ArchDesignActionFinePos(
        FinalPosPlugin& plugin, const DentalBitset& tids, const std::shared_ptr<IArchForm> archUpper,
        const std::shared_ptr<IArchForm> archLower )
      : FinalPosTools::HistoryActionFinePos( plugin, tids ), archUpper_( archUpper ), archLower_( archLower ) {};

    virtual std::string name() const override { return "Final pos - arch design"; }
    virtual void action( Type actionType ) override;
protected:
    std::shared_ptr<IArchForm> archUpper_;
    std::shared_ptr<IArchForm> archLower_;
};

void ArchDesignActionFinePos::action( Type /* actionType*/ )
{
    DentalBitset changedIds = action_();
    if ( archUpper_ )
    {
        auto archObj = DataModel::getArch( DataModel::getActiveJawPair(), JawType::Upper );
        auto curArch = archObj->getArchForm();
        archObj->setArchForm( archUpper_ );
        archUpper_ = curArch;
    }

    if ( archLower_ )
    {
        auto archObj = DataModel::getArch( DataModel::getActiveJawPair(), JawType::Lower );
        auto curArch = archObj->getArchForm();
        archObj->setArchForm( archLower_ );
        archLower_ = curArch;
    }
    plugin_.updateAfterHistory( changedIds.empty() ? nullptr : &changedIds );
}

struct FinalPosDialogStyle : public BaseDialogStyle
{
    FinalPosDialogStyle()
    {
        infoTooltipText_ =
            _t( "<b>What:</b><br><tab>Set planned tooth positions.<br><b>How:</b><br>"
                "<tab>1. Select jaw.<br>"
                "<tab>2. Choose the teeth the tools work on.<br>"
                "<tab>3. Use <b>Redistribute</b>, <b>Arch</b>, and movement tools.<br>"
                "<tab>4. Keep midline, set contact distance, or reset to original position.<br>" );
    }
};

FinalPosPlugin::FinalPosPlugin()
  : PluginParent( "Final Position", WorkflowType::FinalPos, MR::StatePluginTabs::Other, "workflow_fi_pos" ),
    directionType_( IPContactsRedistribution::DirectionType::BetweenCenters )
{
    sInstance = this;
}

FinalPosPlugin::~FinalPosPlugin()
{
    sInstance = nullptr;
}

FinalPosPlugin* FinalPosPlugin::instance()
{
    return sInstance;
}

std::string FinalPosPlugin::disableReason_() const
{
    return {};
}

void FinalPosPlugin::createDialogStyle_()
{
    style_ = std::make_unique<FinalPosDialogStyle>();
}

void FinalPosPlugin::setCameraOnEnable_()
{
    CameraUtils::setFrontView( viewer->viewport().id );
}

bool FinalPosPlugin::onSmilePluginEnable_()
{
    jawPair_ = DataModel::getActiveJawPair();
    // Every opening starts on the whole arch: while this dialog was closed the case itself may have
    // changed, and a selection made for another one would mean nothing here
    setToolsRegionPreset_( ToolsRegionPreset::All );

    // AppStatePlugin sets up what goes with the mode: the bite kept, the offset table from initial to final, the
    // coloring without a jaw switcher of its own, the tooth guides, and the tools technical.WorkflowModes names
    AppState::setWorkflowMode( AppState::WorkflowMode::FinalPosition );

    if ( const auto teethMovementTable = TeethMovementTableWidget::instance() )
    {
        // The button belongs to the panel of the restrictions and not to this dialog. It stands where the
        // design puts it - left of the Stage Restrictions - while what it trims by is the Treatment
        // Restrictions, the right one of the two
        teethMovementTable->setRestrictionsAction(
            s_tr( "Fit within limits" ),
            s_tr( "Trim tooth movements to the limits of the whole treatment plan, not of a single stage." ),
            [this]()
            {
                SET_BUSY_BLOCK;
                Logs::info( "Fit within limits -- pressed" );
                onFixupParameters_();
                Logs::info( "Fit within limits -- applied" );
            },
            // How many teeth the button has to work on, said beside it. Where there are none it is
            // disabled and the plate says so, rather than the two of them going away: a tool that comes
            // and goes is harder to find than one that is off
            [this]() -> TeethMovementTableWidget::RestrictionsNote
            {
                const auto past = teethPastLimits_();
                // Said of the jaws being worked on and not of the case: those are the teeth the button
                // would trim. The warning carries its own orange; the info mark has none of its own and
                // takes the blue the style of the plate names
                const std::string jaws = sJawsName( activeJawTypes_() ) + ":";
                if ( past.empty() )
                    return {
                        SI::UI::cInfoIcon,
                        SI::UI::styleColor( SI::UI::cPanelNoteStyle, HelpersUI::Style::iconColorKey ),
                        jaws,
                        {},
                        s_tr( "all teeth within limits" ),
                        s_tr( "No tooth moves past the limits of the plan." ) };
                return { cPastLimitsIcon,
                         {},
                         jaws,
                         fmt::format( f_tr( "{} teeth" ), past.count() ),
                         s_tr( "past clinical limits" ),
                         {} };
            } );
    }

    // The connection that hears JawTypeSelected is made after this function, so the choice is read back below
    ActiveJaw::set( ActiveJaw::Choice::Both );
    activeJawType_ = DataModel::getJawTypes( jawPair_ ).empty() ? JawType::Unknown : ActiveJaw::jaw();

    checkBoxEraseExportData_ = true;

    switchToFinalStage();
    // Older Set contact distance could flatten an arch and save it so; the tools built on it would go wrong
    sRebuildArchesAwayFromTeeth( jawPair_ );

    initParamsFromConfig_();
    setupMRS_();

    // enable animation mode in staging player
    if ( const auto stagePlayerPlugin = StagePlayerPlugin::instance() )
        stagePlayerPlugin->enableAnimatingMode( true );

    return true;
}

bool FinalPosPlugin::onSmilePluginDisable_()
{
    AppState::resetWorkflowMode();

    // disable animation mode in staging player
    if ( const auto stagePlayerPlugin = StagePlayerPlugin::instance() )
        stagePlayerPlugin->enableAnimatingMode( false );

    resetMRS_();

    switchToInitialStage();

    archShapeWidgets_.clear();

    clearGlowHighlight_();

    alignCBCT_ = false;
    if ( const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() ) )
    {
        Visibility::setCBCTVisible( false, DataModel::getActiveJawPair() );
    }

    if ( const auto teethMovementTable = TeethMovementTableWidget::instance() )
        teethMovementTable->setRestrictionsAction( {}, {}, {} );

    // Last of all: everything above still works on the case this dialog was opened for
    jawPair_ = nullptr;

    return true;
}

void FinalPosPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            glowDirty_ = true;
            if ( event.type() == Event::Type::TeethStagingChanged )
            {
                if ( !isUpdateEnabled_ )
                    return;

                const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() );

                if ( eventData && autoLevelingCheckBoxOn_ && movingToothInProgress_ )
                {
                    for ( const auto& id :
                          eventData->toothIds& DataModel::getTeethIds( DataModel::getActiveJawPair(), activeJawType_ ) )
                    {
                        if ( id == levelingByToothId_ )
                        {
                            autoLeveling_( id, false );
                            break;
                        }
                    }
                }
            }

            // Heard only while it is on: the camera turns to the chosen jaw inside Final Position alone.
            // Both of them is a choice of its own and comes as an unknown jaw - the dialog has to hear
            // that one too, or it goes on working on whichever jaw was chosen before
            if ( event.type() == Event::Type::JawTypeSelected )
            {
                const auto eventData = reinterpret_cast<EventDataJawTypeSelected*>( event.data() );
                setActiveJaw( eventData->jawType );
            }
        } );
}

void FinalPosPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

void FinalPosPlugin::updateGlowHighlight_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    const auto& teethGlow = DentalMaterials::getGlowTeethRegion();
    std::optional<DentalBitset> glowRegion;
    // No glow with All picked: it marks a part of the arch, and a whole arch aglow marks nothing
    if ( matchedToolsRegionPreset_() != ToolsRegionPreset::All )
        glowRegion = selectedMovableTeeth_();
    // the inputs are a few bits; the tooth-status scan behind movableTeeth is not, so it waits for them
    const GlowInputs inputs{ glowRegion, activeJawType_, DentalMaterials::glowHighlightsRevision() };
    if ( !glowDirty_ && inputs == glowInputs_ )
        return;
    glowDirty_ = false;
    glowInputs_ = inputs;

    DentalBitset teeth;
    if ( teethGlow.enabled && inputs.region )
        teeth = FinalPosTools::movableTeeth( activeJawType_, { .teethRegion = inputs.region } );
    for ( const auto& toothIt : DataModel::getTeeth( jawPair ) )
    {
        const auto& tooth = toothIt.value();
        if ( !tooth )
            continue;

        if ( teeth[toothIt.id()] )
            tooth->setGlow( teethGlow );
        else
            tooth->resetGlow();
    }
}

void FinalPosPlugin::clearGlowHighlight_()
{
    glowDirty_ = true;

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    for ( const auto& toothIt : DataModel::getTeeth( jawPair ) )
    {
        if ( toothIt.value() )
            toothIt.value()->resetGlow();
    }
}

void FinalPosPlugin::visibilityOnEnable_()
{
    PluginParent::visibilityOnEnable_();

    if ( const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() ) )
    {
        Visibility::setCBCTVisible( alignCBCT_, DataModel::getActiveJawPair() );
    }
}

void FinalPosPlugin::preDraw_()
{
    if ( !isFinalPosModifiable_() )
    {
        archShapeWidgets_.clear();
    }

    updateGlowHighlight_();
}

void FinalPosPlugin::drawDialogContent_( ImGuiContext* ctx )
{
    if ( !isFullInterface_() )
    {
        drawSimpleTabContent_( ctx );
        return;
    }

    // Told the captions, so that the three of them keep the padding of the design where they fit it
    const std::string simpleTab = s_tr( "Simple" );
    const std::string advancedTab = s_tr( "Advanced" );
    const std::string settingsTab = s_tr( "Settings" );
    if ( !SI::UI::beginTabBar( "##FinalPosTabs", { simpleTab, advancedTab, settingsTab } ) )
        return;

    if ( SI::UI::beginTabItem( simpleTab.c_str() ) )
    {
        drawSimpleTabContent_( ctx );
        SI::UI::endTabItem();
    }
    if ( SI::UI::beginTabItem( advancedTab.c_str() ) )
    {
        drawAdvancedTab_();
        SI::UI::endTabItem();
    }
    if ( SI::UI::beginTabItem( settingsTab.c_str() ) )
    {
        drawSettingsTab_();
        SI::UI::endTabItem();
    }
    SI::UI::endTabBar();
}

void FinalPosPlugin::drawSimpleTabContent_( ImGuiContext* )
{
    drawActiveJawHeader_();

    const bool treatmentPlanLocked = DataModel::getActiveJawPair()->isRevisionLocked();
    if ( treatmentPlanLocked )
    {
        ImGui::TextColored( convertToIm( MR::Color::red() ), "%s", _tr( "Treatment plan is finalized and locked." ) );
        SI::UI::checkbox( _tr( "Erase export on unlock" ), &checkBoxEraseExportData_ );
        const auto unlockLabel = s_tr( "Unlock Treatment Plan" ) + "##FinalPosPlugin";
        if ( SI::UI::button( SI::UI::ButtonType::Tertiary, unlockLabel.c_str(), {} ) )
        {
            DataModel::lockRevision( DataModel::getActiveJawPair(), false );

            if ( checkBoxEraseExportData_ )
            {
                if ( ExportLazyPlugin* exportPlugin = ExportLazyPlugin::instance() )
                {
                    exportPlugin->deleteData();
                }
            }
        }

        return;
    }

    const bool isFinalPosModifiable = isFinalPosModifiable_();
    if ( !isFinalPosModifiable )
    {
        ImGui::TextColored(
            convertToIm( MR::Color::red() ), "%s",
            _tr( "All positioning disabled. Select Final position to adjust it." ) );
        ImGui::BeginDisabled();
    }

    // AI Final Position is not part of the veneer workflow - hide the button for veneer cases.
    const auto& activeJawPair = DataModel::getActiveJawPair();
    const bool isVeneerCase = ( activeJawPair && activeJawPair->getCaseType() == Utils::CaseType::Veneer );
    // On by default now: the button stands for everyone, and the key is left to an account that wants
    // the tool gone altogether rather than merely closed
    const bool allowAiFinalPos =
        MLHelpers::getConfig<bool, "technical.FinalPosPlugin.AIPrediction.allowFinalPosPrediction">() ||
        DeveloperModePlugin::isDeveloperModeEnabled();
    // The two actions of the design share the row at the head of the dialog. The checkbox that used to
    // stand with the AI one is in the Settings tab now, under "AI Fin Pos design"
    const bool aiShown = allowAiFinalPos && !isVeneerCase;

    drawToolsRegionRow_();

    if ( aiShown )
    {
        const auto aiButtonLabel = s_tr( "AI Final Position" ) + "[permission_allow_ai_final_position]";
        // The permission disables the button instead of hiding it, as in the segmentation and the
        // articulation - the same single right a run takes the step on
        const auto disableReason = permissionDisabledReason();
        // The mark of the design beside the caption, as the AI buttons of the other tools carry it
        if ( SI::UI::buttonIconicSvg(
                 SI::UI::ButtonType::Main, SI::UI::cAiStarsIcon, SI::UI::buttonIconSize(), aiButtonLabel.c_str(),
                 { ImGui::GetContentRegionAvail().x, style_->buttonHeight() },
                 _tr( "Automatically set the final tooth position using AI." ), disableReason.c_str() ) )
        {
            Logs::info( "AI Final Position -- pressed (model_id='{}')", aiModelsService_.selectedModelId() );
            startAiFinalPositionPrediction_();
        }
    }

    drawToolsGrid_();

    // Keys of arch editor under info mark: a panel in dialog would make it taller
    SI::UI::separatorIconic(
        s_tr( "Manual tools" ), { SI::UI::infoImageSize(), SI::UI::infoImageSize() },
        []
        {
            SI::UI::infoImage();
            SI::UI::infoFrameTooltipIfHovered( drawArchShapeWidgetHints );
        } );

    const float twoButtonsInRowWidth = ImGuiHelpers::calcItemWidth( 2 );
    const auto archShapeWidgetMenuData = makeArchShapeWidgetMenuData_();
    const bool archDrawn = drawArchShapeWidgetArchButton(
        *archShapeWidgetMenuData, twoButtonsInRowWidth, { {}, SI::UI::ButtonType::Option, cArchIcon } );
    if ( archDrawn )
        ImGui::SameLine();
    if ( !drawArchShapeTeethAngleButton(
             *archShapeWidgetMenuData, twoButtonsInRowWidth, { {}, SI::UI::ButtonType::Option, cAngulationIcon } ) &&
         archDrawn )
        ImGui::NewLine();

    if ( !isFinalPosModifiable )
        ImGui::EndDisabled();
}

void FinalPosPlugin::drawToolsGrid_()
{
    const auto archShapeWidgetMenuData = makeArchShapeWidgetMenuData_();
    const MR::Vector2f buttonSize{ 0.f, style_->buttonHeight() };

    HelpersUI::WithStyle gridStyle( SI::UI::cDialogActionsGridStyle );
    // Measured by the widest caption of each column rather than split in half: "Set contact distance"
    // takes more than a half of the dialog, and the field beside it needs less than one
    const float iconRoom = scaleScreenPoint( 16.f ) + ImGui::GetStyle().ItemInnerSpacing.x;
    const auto columnWidths = ImGuiHelpers::calcButtonColumnWidths(
        { sWidestCaption(
              { s_tr( "Translate to arch" ), s_tr( "Redistribute" ), s_tr( "Set contact distance" ),
                s_tr( "Expand arch" ) } ),
          sWidestCaption( { s_tr( "Align rotations" ), s_tr( "Keep midline" ), s_tr( "Shrink arch" ) } ) },
        { iconRoom, iconRoom } );

    if ( !ImGui::BeginTable( "##FinalPosTools", 2, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX ) )
        return;
    ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, columnWidths[0] );
    ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, columnWidths[1] );

    // The two of the arch, under the names the design gives them rather than the ones the shared menu uses
    ImGui::TableNextColumn();
    drawArchShapeWidgetTranslateButton(
        *archShapeWidgetMenuData, ImGui::GetContentRegionAvail().x,
        { s_tr( "Translate to arch" ), SI::UI::ButtonType::Tertiary, cTranslateToArchIcon } );
    ImGui::TableNextColumn();
    drawArchShapeWidgetRotateButton(
        *archShapeWidgetMenuData, ImGui::GetContentRegionAvail().x,
        { s_tr( "Align rotations" ), SI::UI::ButtonType::Tertiary, cAlignRotationsIcon } );

    ImGui::TableNextColumn();
    const auto redistributeLabel = s_tr( "Redistribute" ) + "##FinalPosPlugin";
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Tertiary, cSpaceEvenlyIcon, SI::UI::buttonIconSize(), redistributeLabel.c_str(),
             { ImGui::GetContentRegionAvail().x, buttonSize.y }, _tr( "Evenly distribute teeth along the arch." ) ) )
    {
        SET_BUSY_BLOCK;
        Logs::info( "Redistribute IP contacts -- pressed" );
        {
            SCOPED_HISTORY( "Redistribute" ); // to undo the diastema closing together with the redistribution
            const FinalPosTools::FinalPosToolsParams params{
                .fixMidLine = fixMidLine_, .teethRegion = selectedMovableTeeth_() };
            // One press, one step to undo, whether it went over one jaw or over both
            for ( const auto jawType : activeJawTypes_() )
            {
                if ( fixMidLine_ &&
                     MLHelpers::getConfig<bool, "clinical.automationTools.closeDiastemaFirstOnRedistribute">() )
                    closeDiastema( jawType, *this, params );
                redistribute( directionType_, jawType, *this, params );
            }
        }
        Logs::info( "Redistribute IP contacts -- applied" );
    }
    ImGui::TableNextColumn();
    const auto keepMidlineLabel = s_tr( "Keep midline" ) + "##FinalPosPlugin";
    // The button across the row is the taller of the two and sets its height; the box stands in the middle
    ImGuiHelpers::alignItemToRowCenter( buttonSize.y, SI::UI::checkboxHeight() );
    SI::UI::checkbox( keepMidlineLabel.c_str(), &fixMidLine_ );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Prevent midline shift during tooth repositioning." ) );

    // The spacing of the Equal preset: the button lays the value of the field beside it over the arch
    ImGui::TableNextColumn();
    const auto contactDistanceLabel = s_tr( "Set contact distance" ) + "##FinalPosPlugin";
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Tertiary, cContactDistanceIcon, SI::UI::buttonIconSize(), contactDistanceLabel.c_str(),
             { ImGui::GetContentRegionAvail().x, buttonSize.y }, _tr( "Set custom interproximal spacing value." ) ) )
    {
        SET_BUSY_BLOCK;
        Logs::info( "Set contact distance -- pressed" );
        presetGapsIndex_ = cEqualPresetGapsIndex;
        redesignArchForm_();
        Logs::info( "Set contact distance -- applied" );
    }
    ImGui::TableNextColumn();
    {
        const auto millimetresLabel = s_tr( "mm" ) + "##FinalPosContactDistance";
        const float unitWidth =
            ImGui::CalcTextSize( millimetresLabel.c_str() ).x + ImGui::GetStyle().ItemInnerSpacing.x;
        ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x - unitWidth );
        ImGuiHelpers::alignItemToRowCenter( buttonSize.y, scaleScreenPoint( SI::UI::cSliderHeight ) );
        const float minContactDistance =
            MLHelpers::getConfig<float, "clinical.automationTools.setContactDistance.minDistance">();
        const float maxContactDistance =
            MLHelpers::getConfig<float, "clinical.automationTools.setContactDistance.maxDistance">();
        SI::UI::drag( millimetresLabel.c_str(), equalPresetValue_, .01f, minContactDistance, maxContactDistance );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Set custom interproximal spacing value." ) );
    }

    // How far they move is the Settings tab's to say
    ImGui::TableNextColumn();
    const auto expandLabel = s_tr( "Expand arch" ) + "##FinalPosPlugin";
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Tertiary, cExpandArchIcon, SI::UI::buttonIconSize(), expandLabel.c_str(),
             { ImGui::GetContentRegionAvail().x, buttonSize.y },
             _tr( "Move the teeth outwards across the arch in the occlusal plane." ) ) )
        expandActiveArch_( archExpansionDistance_ );
    ImGui::TableNextColumn();
    const auto shrinkLabel = s_tr( "Shrink arch" ) + "##FinalPosPlugin";
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Tertiary, cShrinkArchIcon, SI::UI::buttonIconSize(), shrinkLabel.c_str(),
             { ImGui::GetContentRegionAvail().x, buttonSize.y },
             _tr( "Move the teeth inwards across the arch in the occlusal plane." ) ) )
        expandActiveArch_( -archExpansionDistance_ );

    ImGui::EndTable();
}

void FinalPosPlugin::drawAdvancedTab_()
{
    drawActiveJawHeader_();

    const float menuScaling = MR::UI::scale();
    const float twoButtonsInRowWidth = ImGuiHelpers::calcItemWidth( 2 );
    const auto archShapeWidgetMenuData = makeArchShapeWidgetMenuData_();

    SI::UI::sectionHeaderInline( _tr( "Arch design" ) );

    // Every preset but Equal, whose spacing the Simple tab sets by hand: this list is the designs that
    // stand for a case, not a distance. The index of the dialog counts them all, so the two are mapped
    const std::vector<std::string> presetOptions = [this]()
    {
        std::vector<std::string> res;
        res.reserve( presetGaps_.size() - cSpecialPresetGapsFirst );
        for ( size_t i = cSpecialPresetGapsFirst; i < presetGaps_.size(); ++i )
            res.emplace_back( presetGaps_[i].name );
        return res;
    }();
    // Equal is none of this list, so the combo shows the first design of it until one is picked
    specialPresetIndex_ = std::clamp( specialPresetIndex_, 0, int( presetOptions.size() ) - 1 );
    const auto specialDesignLabel = s_tr( "Special design" ) + "##FinalPosPlugin";
    SI::UI::combo( specialDesignLabel.c_str(), &specialPresetIndex_, presetOptions );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Choose predefined interproximal contact spacing." ) );

    // Everything below speaks of the design the combo shows, and Apply is what makes it the one in use:
    // the spacing of Equal belongs to the Simple tab, and choosing a design here is not pressing it
    const int shownPresetIndex = specialPresetIndex_ + int( cSpecialPresetGapsFirst );

    // Which jaws this design is written for, said outright: a design of a case shapes the one arch it
    // was made for, and the jaw being worked on is the user's to choose
    const auto designJaws = presetDesignJaws_( shownPresetIndex );
    SI::UI::note( presetDesignNote_( shownPresetIndex, designJaws ) );

    const auto applyLabel = s_tr( "Apply" ) + "##FinalPosPlugin";
    const auto applyDisableReason =
        designJaws.empty() ? s_tr( "This design has nothing for the jaw being worked on." ) : std::string{};
    if ( SI::UI::button(
             SI::UI::ButtonType::Main, applyLabel.c_str(), { twoButtonsInRowWidth, style_->buttonHeight() },
             _tr( "Adjust arch shape and spacing for a custom setup." ), applyDisableReason.c_str() ) )
    {
        SET_BUSY_BLOCK;
        Logs::info( "Redesign arch form -- pressed" );
        presetGapsIndex_ = shownPresetIndex;
        redesignArchForm_();
        Logs::info( "Redesign arch form -- applied" );
    }

    SI::UI::sectionHeaderInline( _tr( "Arch tools" ) );

    const auto autoLevelingLabel = s_tr( "Auto Leveling" ) + "##FinalPosPlugin";
    if ( SI::UI::pushButton(
             SI::UI::ButtonType::Option, autoLevelingLabel.c_str(),
             { ImGuiHelpers::calcItemWidth( 1 ), style_->buttonHeight() }, autoLevelingCheckBoxOn_,
             _tr( "Automatically level the selected arch for a smoother curve." ) ) )
    {
        Logs::info( "Auto Leveling -- pressed" );
    }

    drawArchShapeWidgetArchModelCombo( *archShapeWidgetMenuData );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Select the mathematical model used to generate arch shape." ) );
    drawArchShapeWidgetInterControlsSlider( *archShapeWidgetMenuData );

    SI::UI::sectionHeader( _tr( "Apply Arch Expand/Shrink" ) );

    drawQuickArchExpansionButtons_();

    const bool isFinalPosModifiable = isFinalPosModifiable_();
    if ( !isFinalPosModifiable )
        ImGui::BeginDisabled();

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        // Both of the arch at once, which the two buttons of the Simple tab do apart: of use while the
        // tools are worked on, and not a thing the design offers
        drawArchShapeWidgetArchShapeButton(
            *archShapeWidgetMenuData, { {}, SI::UI::ButtonType::Tertiary, cShapeToArchIcon } );

        SI::UI::sectionHeaderInline( _tr( "Visual Tools" ) );

        {
            const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );

            if ( !cbct )
            {
                ImGui::BeginDisabled();
            }

            const auto showCBCTLabel = s_tr( "Show CBCT-aligned jaws" ) + "##FinalPosPlugin";
            if ( SI::UI::checkbox( showCBCTLabel.c_str(), &alignCBCT_ ) )
            {
                if ( cbct )
                {
                    SET_BUSY_BLOCK;
                    Visibility::setCBCTVisible( alignCBCT_, DataModel::getActiveJawPair() );
                    if ( alignCBCT_ )
                    {
                        const auto pluginVolumeRender =
                            std::dynamic_pointer_cast<CustomizeSmileToolMixin<CustomMRVolumeRenderingPlugin>>(
                                MR::RibbonSchemaHolder::schema().items["Volume Render"].item );
                        pluginVolumeRender->enable( true );
                    }
                }
            }

            std::string cbctReason;
            if ( !cbct )
            {
                ImGui::EndDisabled(); // end before the tooltip !!
                if ( const auto checkCBCT = DataModel::checkCBCTScanExists( DataModel::getActiveJawPair() );
                     !checkCBCT )
                    cbctReason = checkCBCT.error();
            }
            // What the checkbox is for, and under it the reason it is off: the one tooltip that says both
            ImGuiHelpers::setTooltipAndDisableReasonIfHovered( _tr( "Toggle CBCT overlay." ), cbctReason.c_str() );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Tertiary, "Select crowns##FinalPosPlugin",
                 { twoButtonsInRowWidth, 32 * menuScaling } ) )
        {
            sSelectCrowns();
        }

        // FDA approval supplementary code, for validation only (not production): articulate jaw to move
        // tooth at global 0 and orient its anatomical basis to XYZ.
        if ( SI::UI::collapsingHeader( "FDA approval supplementary code" ) )
        {
            ImGui::InputInt( "Tooth FDI", &toothFDI_debugFDA_ );
            SI::UI::checkbox( "FiPos", &fiPos_debugFDA_ );
            if ( SI::UI::button(
                     SI::UI::ButtonType::Tertiary, "Articulate For Make Tooth In Center##FinalPosPlugin",
                     { twoButtonsInRowWidth, 32 * menuScaling } ) )
            {
                ToothID tid = ToothID::fromFdi( toothFDI_debugFDA_ );
                if ( tid.isValid() )
                {
                    articulateForMakeToothInCenter( tid, fiPos_debugFDA_ );
                }
            }
        }

#ifndef __EMSCRIPTEN__
        // a folder of training data: desktop only
        if ( SI::UI::collapsingHeader( "Export for ML" ) )
        {
            // Choose which revision becomes "main" in the export: the one we are working in now (default) or the
            // case's stored main. Both export the full ML pack, normalised into the ML-model basis.
            SI::UI::radioButton( "Actual (current) revision##FinalPosMlExport", &exportForMlTargetMode_, 0 );
            SI::UI::radioButton( "Main revision##FinalPosMlExport", &exportForMlTargetMode_, 1 );
            if ( SI::UI::button(
                     SI::UI::ButtonType::Tertiary, "Export for ML...##FinalPosPlugin",
                     { twoButtonsInRowWidth, 32 * menuScaling } ) )
            {
                exportCurrentCaseForMl_( exportForMlTargetMode_ == 0 );
            }
        }
#endif
    }

    if ( !isFinalPosModifiable )
        ImGui::EndDisabled();
}

void FinalPosPlugin::drawSettingsTab_()
{
    drawActiveJawHeader_();

    // Same two conditions the AI button in the Simple tab stands under: its setting goes where it goes
    const auto& activeJawPair = DataModel::getActiveJawPair();
    const bool isVeneerCase = ( activeJawPair && activeJawPair->getCaseType() == Utils::CaseType::Veneer );
    const bool allowAiFinalPos =
        MLHelpers::getConfig<bool, "technical.FinalPosPlugin.AIPrediction.allowFinalPosPrediction">() ||
        DeveloperModePlugin::isDeveloperModeEnabled();
    if ( allowAiFinalPos && !isVeneerCase )
    {
        SI::UI::sectionHeaderInline( _tr( "AI Fin Pos design" ) );
        const auto predictLabel = s_tr( "Start from the current tooth positions" ) + "##FinalPosPlugin";
        SI::UI::checkbox( predictLabel.c_str(), &predictFromCurrentToothPosition_ );

        // The model a run is made with stands with the rest of what the run is told, and not over the
        // button that starts it
        const bool allowAiModelSelection =
            MLHelpers::getConfig<bool, "technical.FinalPosPlugin.AIPrediction.allowFinalPosModelSelection">() ||
            DeveloperModePlugin::isDeveloperModeEnabled();
        if ( allowAiModelSelection )
            aiModelsService_.drawSelector( ImGui::GetContentRegionAvail().x );
    }

    // What the redistribution is told before it is run: the tool itself stands in the Simple tab
    SI::UI::sectionHeaderInline( _tr( "Redistribute" ) );
    // No line over this one: it stands under the heading of the block, not against the top of a dialog
    SI::UI::sectionHeader( _tr( "Interproximal Contacts" ), false );
    int type = static_cast<int>( directionType_ );
    static const std::vector<std::string> directionOptions = { "Between centers", "Mesial direction" };
    const auto directionLabel = s_tr( "Direction" ) + "##FinalPosPlugin";
    if ( SI::UI::combo( directionLabel.c_str(), &type, directionOptions ) )
    {
        directionType_ = static_cast<IPContactsRedistribution::DirectionType>( type );
    }
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Choose how to calculate spacing: between centers or mesial direction." ) );

    drawArchExpansionSettings_();
}

#ifndef __EMSCRIPTEN__
void FinalPosPlugin::exportCurrentCaseForMl_( bool useActiveRevision )
{
    const std::filesystem::path folder = MR::openFolderDialog();
    if ( folder.empty() )
        return; // user cancelled the folder picker

    const auto preXf = DataModel::buildCaseToMlBasisXf( DataModel::getMlBasisDirections() );
    if ( !preXf )
    {
        HelpersUI::ImGuiShowModalDialog( {
            .dialogType = HelpersUI::ModalDialogType::Error,
            .name = "Export for ML",
            .texts = { fmt::format( "Cannot build ML-model basis transform: {}", preXf.error() ) },
        } );
        return;
    }

    // SI-app case lives in the app's OF basis -> normalise into the ML-model basis (same preXf the live service uses).
    Ml::ExportForMlOptions opts;
    opts.toMlBasisXf = *preXf;
    if ( useActiveRevision )
        opts.overrideMainJawPairIndex = DataModel::Case::instance().getActiveJawPairIndex();
    // else: leave overrideMainJawPairIndex unset -> use the case's stored main revision.

    // UI button: write into "<case>-ml-export/" under the chosen folder (instead of the default "<case>/").
    const std::string caseStem = MR::utf8string( DataModel::Case::instance().getCaseFileName() );
    if ( !caseStem.empty() )
        opts.outputSubfolderName = caseStem + "-ml-export";

    const auto res = Ml::exportForFinalPosModelLearning( folder, opts );
    const bool written = res && *res == Ml::ExportOutcome::Written;
    const std::filesystem::path outDir = opts.outputSubfolderName ? ( folder / *opts.outputSubfolderName ) : folder;
    HelpersUI::ImGuiShowModalDialog( {
        .dialogType = written ? HelpersUI::ModalDialogType::Info : HelpersUI::ModalDialogType::Error,
        .name = "Export for ML",
        .texts =
            { written   ? fmt::format( "Exported ML data under {}", PathUtils::pathToString( outDir ) )
                  : res ? std::string( "No setup has any tooth with a non-identity final transform; nothing to write." )
                        : res.error() },
    } );
}
#endif

void FinalPosPlugin::articulateForMakeToothInCenter( const ToothID& tid, bool fiPos )
{
    auto tooth = DataModel::getTooth( DataModel::getActiveJawPair(), tid );
    if ( !tooth )
        return;

    auto jaw = DataModel::getJaw( DataModel::getActiveJawPair(), tid.jawType() );
    if ( !jaw )
        return;

    auto xf = ( fiPos ) ? tooth->xf() : MR::AffineXf3f();
    const MR::AffineXf3f worldToLocalXf = XfUtils::worldToBasis(
        xf.A * tooth->getBuccalDirection(), xf.A * tooth->getOcclusalDirection(), xf( tooth->getOrigin() ) );

    jaw->setArticulation( worldToLocalXf.inverse() );
    jaw->setXf( worldToLocalXf.inverse() );
}

Workflow::IWorkflowState::Work FinalPosPlugin::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Workflow::IWorkflowState::Work work;
    if ( isAvailable() ) // check if plugin is available
    {
        if ( jawPair )
        {
            work.hasWork = true;
            const int finalStageIndex = DataModel::StageController::instance().getFinal().index;
            for ( const auto id : DataModel::getTeethIdsPresented( jawPair, finalStageIndex ) )
            {
                if ( DataModel::calcToothStageTransform(
                         jawPair, id, DataModel::StageController::instance().getFinal().index ) !=
                     DataModel::calcToothStageTransform(
                         jawPair, id,
                         DataModel::StageController::instance().getInitial().index ) ) // has not initial
                // transform
                {
                    work.hasWork = false;
                    break;
                }
            }

            // Fast-forward: callback set only when already active (two-pass pattern like
            // SegmentationPlugin::hasWork()). Watchout: the AI step schedules work async and modal errors can cycle
            // until MAX_WORKS_PER_PLUGIN.
            if ( work.hasWork && isActive() && permissionDisabledReason().empty() )
            {
                work.callback = [this]()
                {
                    startAiFinalPositionPrediction_();
                };
                work.callbackDefinition = "Run AI Final Position.";
            }
        }
    }
    return work;
}

void FinalPosPlugin::initParamsFromConfig_()
{
    directionType_ = static_cast<IPContactsRedistribution::DirectionType>(
        MLHelpers::getConfig<int, "technical.IPContactsRedistribution.defaultDirections">() );

    const auto& strategy = MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
    presetGaps_ = strategy.presetGaps;

    predictFromCurrentToothPosition_ =
        MLHelpers::getConfig<bool, "technical.FinalPosPlugin.AIPrediction.doPredictFromCurrentToothPosition">();

    archExpansionDistance_ = MLHelpers::getConfig<float, "clinical.automationTools.archExpansion.defaultDistance">();
    // Smart by default: each tooth moves by room its restrictions leave
    archExpansionModeIndex_ = int( TeethPositioning::ArchExpansionMode::Smart );
}

void FinalPosPlugin::setupMRS_()
{
    compassPlugin_ = ExperimentalCompassPlugin::instance();
    if ( !compassPlugin_ )
        return;

    ExperimentalCompassPlugin::SetupObject object;
    object.pick = [this]( const std::shared_ptr<MR::Object>& obj )
    {
        if ( const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
        {
            if ( tooth == DataModel::getTooth( DataModel::getActiveJawPair(), tooth->getToothID() ) )
            {
                if ( !isFinalPosModifiable_() )
                    return false;

                return DataModel::isToothMovableInFinePos( DataModel::getActiveJawPair(), tooth->getToothID() );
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
        if ( const auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
        {
            xf = TeethTransforms::getToothCompassXf(
                DataModel::getJawPairFromChild( toothObj ), *toothObj, ToothAxes::get() );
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

            if ( event.type() == CompassEvent::Type::StartModify )
            {
                // not use compass history
                startMoveUnitWithHistoryPoint_( toothObj, nullptr );

                const auto updatedIds = DentalBitset::fromVector( { toothObj->getToothID() } );
                TeethTransforms::updateTeethFinalTransformsInDataModelFromCurrentXf(
                    DataModel::getActiveJawPair(), updatedIds );
            }
            else if ( event.type() == CompassEvent::Type::ProcessModify )
            {
                DentalBitset teethIds;
                teethIds.insert( toothObj->getToothID() );

                const auto& alsoModifiedObjects =
                    ( (const CompassEventProcessModifyData*)event.data() )->alsoModifiedObjects;
                for ( auto& alsoModifiedObj : alsoModifiedObjects )
                {
                    if ( auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( alsoModifiedObj ) )
                        teethIds.insert( tooth->getToothID() );
                }
                if ( !teethIds.empty() )
                {
                    movingToothInProgress_ = true;
                    TeethTransforms::updateTeethFinalTransformsInDataModelFromCurrentXf(
                        DataModel::getActiveJawPair(), teethIds );
                }
            }
            else if ( event.type() == CompassEvent::Type::EndModify )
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
                    TeethTransforms::updateTeethFinalTransformsInDataModelFromCurrentXf(
                        DataModel::getActiveJawPair(), teethIds );
                    saveHistoryPoint_();
                }
                movingToothInProgress_ = false;
            }
        } );
    PluginsManager::activatePlugin( compassPlugin_ );
}

void FinalPosPlugin::resetMRS_()
{
    if ( !compassPlugin_ )
        return;

    compassConnection_.disconnect();
    compassPlugin_->unregisterObject( registeredCompassObject_ );
    if ( !compassPlugin_->isAvailable() )
        compassPlugin_->enable( false );
}

bool FinalPosPlugin::isFinalPosModifiable_() const
{
    if ( !DataModel::StageController::instance().isFinalActive() )
        return false; // final stage is not active

    if ( AnimationPlugin::instance()->isAnimatingActive() )
        return false; // animation is active

    return true;
}

void FinalPosPlugin::redesignArchForm_()
{
    Logs::info( "Redesign arch" );

    const int finalStageIndex = DataModel::StageController::instance().getFinal().index;

    const float precision = MLHelpers::getConfig<float, "technical.ArchDesign.precision">();
    const int maxIterations = MLHelpers::getConfig<int, "technical.ArchDesign.maxIterations">();
    const float missedToothThreshold = MLHelpers::getConfig<float, "technical.ArchDesign.missedToothThreshold">();

    const auto jawTypes = presetDesignJaws_( presetGapsIndex_ );
    if ( jawTypes.empty() )
        return;

    // The arches as they are now, both of them in the one action: a press on Apply is a single step to
    // undo, whichever jaws it went over
    std::shared_ptr<IArchForm> upperArch;
    std::shared_ptr<IArchForm> lowerArch;
    for ( const auto jawType : jawTypes )
    {
        if ( const auto archObj = DataModel::getArch( jawPair_, jawType ) )
        {
            if ( const auto archForm = archObj->getArchForm() )
                jawType == JawType::Upper ? upperArch = archForm : lowerArch = archForm;
        }
    }

    MR::AppendHistory<ArchDesignActionFinePos>(
        *this, DataModel::getTeethIdsPresented( jawPair_, finalStageIndex ), upperArch, lowerArch );

    // The spacing asked for is the same on both: the presets are of a case, not of a jaw
    DentalContainer<std::pair<float, float>> presets = presetGaps_[presetGapsIndex_].values;
    if ( presetGapsIndex_ == cEqualPresetGapsIndex )
        for ( const auto& id : presets.range() )
            presets[id.id()].first = presets[id.id()].second = equalPresetValue_;

    DentalContainer<MR::AffineXf3f> newTeethXf;
    RedesignArch::UnfittedTeeth unfittedTeeth;

    for ( const auto jawType : jawTypes )
    {
        // Whether the jaw is shown is no business of a tool: what it works on is what the switcher says
        const auto jaw = DataModel::getJaw( jawPair_, jawType );
        if ( !jaw )
            continue;

        const auto teeth = DataModel::getTeeth( jawPair_, jawType );
        const auto presented = DataModel::getTeethIdsPresented( jawPair_, finalStageIndex, jawType );

        const auto transforms = DataModel::calcTeethStageOrCurrentTransforms(
            DataModel::getActiveJawPair(), presented, DataModel::getActiveStageIndex() );
        DentalContainer<MR::Vector3f> points;
        for ( auto id : presented )
        {
            points[id] = transforms[id]( teeth[id]->getOrigin() );
        }

        const IPContactsRedistribution::RedistributeByArchParams params{
            .presented = presented,
            .teeth = teeth,
            .points = points,
            .gaps = presets,
            .jaw = jaw,
            .maxIterations = maxIterations,
            .precision = precision,
            .missedToothThreshold = missedToothThreshold,
            .measureContact = TeethContacts::ContactMeasurer::atTreatmentEnd( *jawPair_ ) };

        const auto movable = FinalPosTools::movableTeeth( jawType, { .teethRegion = selectedMovableTeeth_() } );

        const auto redesignedTeeth = RedesignArch::buildNewArch( jawPair_, jawType, params, transforms, movable );
        for ( const auto& xf : redesignedTeeth.transforms )
        {
            newTeethXf[xf.id()] = *xf;
        }
        unfittedTeeth |= redesignedTeeth.unfittedTeeth;
    }

    TeethTransforms::updateTeethFinalTransformsInDataModel( jawPair_, newTeethXf );

    recreateActiveArchShapeWidget_();

    if ( !unfittedTeeth.empty() )
        showUnfittedTeethWarning_( unfittedTeeth );
}

void FinalPosPlugin::showUnfittedTeethWarning_( const RedesignArch::UnfittedTeeth& unfittedTeeth )
{
    std::vector<std::string> texts;
    sAddUnfittedTeethText(
        texts, unfittedTeeth.withoutRoom, "no room on the arch",
        s_tr( "The gaps could not be set for teeth {}: they do not fit the arch." ) );
    sAddUnfittedTeethText(
        texts, unfittedTeeth.withRoomToSpare, "room to spare on the arch",
        s_tr( "The gaps could not be set for teeth {}: the arch leaves them more room than they fill." ) );
    sAddUnfittedTeethText(
        texts, unfittedTeeth.failed, "the layout failed", s_tr( "The gaps could not be set for teeth {}." ) );

    HelpersUI::ImGuiShowModalDialog( {
        .dialogType = HelpersUI::ModalDialogType::Warning,
        .name = s_tr( "Arch design" ),
        .texts = std::move( texts ),
    } );
}

void FinalPosPlugin::startAiFinalPositionPrediction_()
{
    static auto onError = []( const std::string& msg )
    {
        HelpersUI::ImGuiShowModalDialog( {
            .dialogType = HelpersUI::ModalDialogType::Error,
            .name = s_tr( "AI Final Position" ),
            .texts = { msg },
        } );
    };

    const bool chargeMeteredAction = DataModel::isCaseOpenedFromCMS();

    runAiFinalPositionPrediction_(
        aiModelsService_.selectedModelId(), selectedMovableTeeth_(), predictFromCurrentToothPosition_,
        chargeMeteredAction,
        /*onDone=*/nullptr, onError );
}

void FinalPosPlugin::runAiFinalPositionPredictionHeadless(
    const std::string& modelId, std::function<void()> onDone, std::function<void( const std::string& )> onError )
{
    // Force initial stage + predict-from-current so the model's input frame is the initial arrangement
    // (predict-from-current builds clouds from tooth->xf() at the current stage, so the stage must be initial).
    switchToInitialStage();

    // No dialog stands behind this one, so there is no pick to narrow the prediction to: what it may move
    // is what the data model calls movable in final position. jawPair_ belongs to an open dialog and is
    // empty here, which is why the pair is asked for rather than kept
    const auto region = DataModel::getTeethIdsMovableInFinePos( DataModel::getActiveJawPair() );

    // batch screenshot runs are not billed, so the metered action is deliberately skipped here
    runAiFinalPositionPrediction_(
        modelId, region, /*predictFromCurrent=*/true, /*chargeMeteredAction=*/false, std::move( onDone ),
        std::move( onError ) );
}

void FinalPosPlugin::resolveAiModelByName(
    const std::string& modelName, std::function<void( const std::string& )> onResolved,
    std::function<void( const std::string& )> onError )
{
    aiModelsService_.fetchModels(
        [modelName, onResolved, onError]( const std::vector<FinalPosAiModelsService::ModelInfo>& models )
        {
            std::string matchedId;
            int matches = 0;
            std::string available;
            for ( const auto& m : models )
            {
                if ( !available.empty() )
                    available += ", ";
                available += m.name;
                if ( m.name == modelName )
                {
                    ++matches;
                    matchedId = m.modelId;
                }
            }
            if ( matches == 1 )
            {
                if ( onResolved )
                    onResolved( matchedId );
            }
            else if ( matches == 0 )
            {
                if ( onError )
                    onError(
                        fmt::format(
                            "AI Final Position model '{}' not found. Available models: [{}]", modelName,
                            available.empty() ? std::string( "none" ) : available ) );
            }
            else
            {
                if ( onError )
                    onError(
                        fmt::format(
                            "AI Final Position model name '{}' is ambiguous ({} models share it); cannot select by name.",
                            modelName, matches ) );
            }
        },
        [onError]( const std::string& err )
        {
            if ( onError )
                onError( fmt::format( "failed to fetch AI Final Position models: {}", err ) );
        } );
}

void FinalPosPlugin::drawArchExpansionSettings_()
{
    SI::UI::sectionHeaderInline( _tr( "Arch expand/shrink" ) );

    SI::UI::modeSwitcher(
        "##ArchExpansionModeFinalPosPlugin", { s_tr( "Simple" ), s_tr( "Smart" ) }, archExpansionModeIndex_,
        { 0.f, SI::UI::getSegmentedSwitcherHeightUnscaled() }, {},
        { s_tr( "Move every tooth by the same distance." ),
          s_tr( "Move the teeth in proportion to the room their clinical restrictions leave." ) } );

    const float minDistance = MLHelpers::getConfig<float, "clinical.automationTools.archExpansion.minDistance">();
    const float maxDistance = MLHelpers::getConfig<float, "clinical.automationTools.archExpansion.maxDistance">();
    const auto distanceLabel = s_tr( "Expansion Distance" ) + "##FinalPosPlugin";
    // As wide as the design draws it, with the caption beside it in what is left of the row
    ImGui::SetNextItemWidth( scaleScreenPoint( cSettingsSliderWidth ) );
    SI::UI::slider( distanceLabel.c_str(), archExpansionDistance_, minDistance, maxDistance, "%.2f mm" );
    if ( auto testEngineValue = MR::UI::TestEngine::createValue(
             "Expansion Distance##FinalPosPlugin", archExpansionDistance_, minDistance, maxDistance ) )
    {
        archExpansionDistance_ = *testEngineValue;
        MR::UI::detail::markItemEdited( ImGui::GetItemID() );
    }
    if ( ImGui::IsItemDeactivatedAfterEdit() )
        Logs::info( "Expansion Distance slider set to {}", archExpansionDistance_ );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "How far Expand arch and Shrink arch move the teeth." ) );

    // buttons these settings serve stand in Simple tab
    SI::UI::hintText( _tr( "Settings affect \"Expand arch\" / \"Shrink arch\" presets." ) );
}

void FinalPosPlugin::drawQuickArchExpansionButtons_()
{
    std::vector<float> quickDistances;
    for ( const float quickDistance :
          MLHelpers::getConfig<std::vector<float>, "clinical.automationTools.archExpansion.quickDistances">() )
        quickDistances.push_back( -quickDistance );
    std::ranges::sort( quickDistances );
    for ( size_t i = quickDistances.size(); i > 0; --i )
        quickDistances.push_back( -quickDistances[i - 1] );

    const MR::Vector2f quickButtonSize{
        ImGuiHelpers::calcItemWidth( int( quickDistances.size() ) ), 24 * MR::UI::scale() };
    for ( size_t i = 0; i < quickDistances.size(); ++i )
    {
        if ( i > 0 )
            ImGui::SameLine();
        const auto quickLabel = fmt::format( "{:+g}##ArchExpansionQuickFinalPosPlugin{}", quickDistances[i], i );
        if ( SI::UI::button(
                 SI::UI::ButtonType::Tertiary, quickLabel.c_str(), quickButtonSize,
                 _tr( "Shrink (-) or expand (+) the arch by this many millimetres at once." ) ) )
            expandActiveArch_( quickDistances[i] );
    }
}

void FinalPosPlugin::expandActiveArch_( const float distance )
{
    SET_BUSY_BLOCK;
    const auto mode = static_cast<TeethPositioning::ArchExpansionMode>( archExpansionModeIndex_ );
    Logs::info( "Arch expansion by {} mm, mode {} -- pressed", distance, magic_enum::enum_name( mode ) );
    {
        // One press, one step to undo: each jaw writes a history action of its own
        SCOPED_HISTORY( "Arch expansion" );
        for ( const auto jawType : activeJawTypes_() )
            FinalPosTools::expandArch(
                *this, jawPair_, jawType, distance, mode, { .teethRegion = selectedMovableTeeth_() } );
    }
    recreateActiveArchShapeWidget_();
    Logs::info( "Arch expansion -- applied" );
}

std::vector<JawType> FinalPosPlugin::activeJawTypes_() const
{
    if ( activeJawType_ != JawType::Unknown )
        return { activeJawType_ };
    return DataModel::getJawTypes( jawPair_ );
}

DentalBitset FinalPosPlugin::selectedMovableTeeth_() const
{
    if ( !jawPair_ )
        return {};

    // With both jaws active a preset counts twice as many teeth as it does on one
    const auto picked =
        ( toolsRegionSelector_.range( JawType::Upper ) | toolsRegionSelector_.range( JawType::Lower ) ) &
        sActiveJawsTeeth();

    DentalBitset result;
    for ( const auto toothId : picked )
    {
        // A locked, missing or pontic tooth is none of a tool's business, so it is none of the count
        if ( DataModel::isToothMovableInFinePos( jawPair_, toothId ) )
            result.insert( toothId );
    }
    return result;
}

std::vector<JawType> FinalPosPlugin::presetDesignJaws_( const int presetIndex ) const
{
    return presetDesignJaws_( presetIndex, activeJawTypes_() );
}

std::vector<JawType> FinalPosPlugin::presetDesignJaws_(
    const int presetIndex, const std::vector<JawType>& jawTypes ) const
{
    // A design is written for the jaw it shapes - Class II for the upper, Class III for the lower - and
    // the gaps of the other one are simply absent from it. Asked for a jaw it says nothing about, the
    // table answers zero for every tooth, which would close the arch up tight, so that jaw is left alone
    if ( presetIndex < 0 || presetIndex >= int( presetGaps_.size() ) )
        return {};

    const auto& teeth = presetGaps_[presetIndex].values.index();
    std::vector<JawType> result;
    for ( const auto jawType : jawTypes )
    {
        if ( !( teeth & DentalBitset::Presets::jawTeeth( jawType ) ).empty() )
            result.push_back( jawType );
    }
    return result;
}

std::string FinalPosPlugin::presetDesignNote_( const int presetIndex, const std::vector<JawType>& designJaws ) const
{
    std::string note;
    if ( presetIndex >= 0 && presetIndex < int( presetGaps_.size() ) )
    {
        const auto& designName = presetGaps_[presetIndex].name;
        if ( !designJaws.empty() )
        {
            note = fmt::format( f_tr( "{} designs {}." ), designName, sJawsName( designJaws ) );
        }
        else
        {
            const auto caseDesignJaws = presetDesignJaws_( presetIndex, DataModel::getJawTypes( jawPair_ ) );
            note = sDesignForOtherJawNote(
                designName, caseDesignJaws.empty() ? JawType::Unknown : caseDesignJaws.front() );
        }
    }
    return note;
}

DentalBitset FinalPosPlugin::presetMovableTeeth_( const ToolsRegionPreset preset ) const
{
    if ( !jawPair_ )
        return {};

    DentalBitset result;
    for ( const auto toothId : sToolsRegionPresetTeeth( preset ) & sActiveJawsTeeth() )
    {
        if ( DataModel::isToothMovableInFinePos( jawPair_, toothId ) )
            result.insert( toothId );
    }
    return result;
}

std::optional<ToolsRegionPreset> FinalPosPlugin::matchedToolsRegionPreset_() const
{
    // A preset is pressed while what is picked is exactly what it picks, and a tooth taken away by hand -
    // or added outside it - is what lets it go. The picks themselves are what the tools are given
    const auto selected = selectedMovableTeeth_();
    for ( const auto preset :
          { ToolsRegionPreset::All, ToolsRegionPreset::Front, ToolsRegionPreset::Left, ToolsRegionPreset::Right } )
    {
        if ( !selected.empty() && selected == presetMovableTeeth_( preset ) )
            return preset;
    }
    return std::nullopt;
}

void FinalPosPlugin::setToolsRegionPreset_( const ToolsRegionPreset preset )
{
    const auto teeth = sToolsRegionPresetTeeth( preset );
    toolsRegionSelector_.setRange( JawType::Upper, teeth & DentalBitset::Presets::upperTeeth() );
    toolsRegionSelector_.setRange( JawType::Lower, teeth & DentalBitset::Presets::lowerTeeth() );
}

void FinalPosPlugin::drawToolsRegionRow_()
{
    // Compact: a separator of MeshLib keeps 12 under itself, which the row of the design does not have
    SI::UI::sectionHeaderInline( _tr( "Selected teeth" ), true );

    const float side = scaleScreenPoint( cToolsRegionButtonSize );
    const MR::Vector2f buttonSize{ side, side };

    // Three cells of a line as tall as the design has it: the mark of what is picked, the text about it,
    // and the reset. The text is the one that changes, and a cell of its own is what keeps it from moving
    // the other two
    const auto resetToInitialLabel = s_tr( "Reset to Initial Position" ) + "##FinalPosPlugin";
    const float resetButtonHeight = style_->buttonHeight();
    const float resetButtonWidth = ImGuiHelpers::calcButtonWidth(
        resetToInitialLabel, 0.f, SI::UI::getStyleButton( SI::UI::ButtonType::Destructive ) );
    const float rowHeight = std::max( side, resetButtonHeight );

    const auto matchedPreset = matchedToolsRegionPreset_();
    const auto selected = selectedMovableTeeth_();
    // numbers of picked teeth in order of tooth chart, line for each jaw; nothing picked - no tooltip
    std::string selectedNames;
    if ( const auto upper = selected & DentalBitset::Presets::upperTeeth(); !upper.empty() )
        selectedNames = fmt::format( f_tr( "U: {}" ), sJoinedToothNames( upper ) );
    if ( const auto lower = selected & DentalBitset::Presets::lowerTeeth(); !lower.empty() )
    {
        if ( !selectedNames.empty() )
            selectedNames += '\n';
        selectedNames += fmt::format( f_tr( "L: {}" ), sJoinedToothNames( lower, /*reversed=*/true ) );
    }
    const auto showSelectedTeeth = [&selectedNames]()
    {
        if ( !selectedNames.empty() )
            ImGuiHelpers::setEnabledTooltipIfHovered( selectedNames.c_str() );
    };
    // The grid of a single row: it keeps the room between its cells and none above or below itself
    HelpersUI::WithStyle rowStyle( SI::UI::cDialogActionsRowStyle );
    if ( ImGui::BeginTable( "##ToolsRegionRow", 3, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX ) )
    {
        ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, side );
        ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, resetButtonWidth );
        // The height of the line is the design's own and not what its cells came to
        ImGui::TableNextRow( ImGuiTableRowFlags_None, rowHeight );

        // The mark of the preset the pick answers to, where one does. Painted in what the buttons of the
        // row below paint their icons with, and not in the colours of the file: those carry the green of
        // our own brand, which an account that rebrands cannot reach
        ImGui::TableNextColumn();
        ImGuiHelpers::alignItemToRowCenter( rowHeight, side );
        SI::UI::icon(
            matchedPreset ? sToolsRegionIcon( *matchedPreset ) : cToolsRegionChartIcon, cToolsRegionButtonSize,
            SI::UI::styleColor(
                SI::UI::getStyleButton( SI::UI::ButtonType::Option ), HelpersUI::Style::iconColorKey ) );
        showSelectedTeeth();

        // The jaws and the preset where there is one; which teeth the pick came to is told by tooltip
        ImGui::TableNextColumn();
        const float textWidth = ImGui::GetContentRegionAvail().x;
        const std::string presetName = matchedPreset ? " " + sToolsRegionName( *matchedPreset ) : std::string{};
        const std::string heading = SI::UI::jawChoiceName( ActiveJaw::get() ) + presetName;
        {
            HelpersUI::WithStyle textStyle( SI::UI::cDialogInstructionStyle );
            ImGuiHelpers::alignItemToRowCenter(
                rowHeight, ImGui::CalcTextSize( heading.c_str(), nullptr, false, textWidth ).y );
            ImGui::PushTextWrapPos( ImGui::GetCursorPosX() + textWidth );
            ImGui::TextUnformatted( heading.c_str() );
            ImGui::PopTextWrapPos();
        }
        showSelectedTeeth();

        ImGui::TableNextColumn();
        ImGuiHelpers::alignItemToRowCenter( rowHeight, resetButtonHeight );
        bool resetPressed = false;
        {
            // Guard ends with button: it reads hover of last item as it goes
            const auto noSelectionGuard =
                selected.count() == 0 ? ImGuiHelpers::setItemDisable( s_tr( "Select the teeth to reset." ) ) : nullptr;
            resetPressed = SI::UI::button(
                SI::UI::ButtonType::Destructive, resetToInitialLabel.c_str(), { resetButtonWidth, resetButtonHeight },
                _tr( "Return the selected teeth to their initial position; the other teeth stay where they are. "
                     "Stages are reset for the selected teeth alone." ) );
        }
        if ( resetPressed )
        {
            SET_BUSY_BLOCK;
            Logs::info( "Reset teeth to initial stage -- pressed" );
            onPressResetButton_();
            Logs::info( "Reset teeth to initial stage -- applied" );
        }

        ImGui::EndTable();
    }

    // The four of them stand for one another, the way radio buttons do
    for ( const auto preset :
          { ToolsRegionPreset::All, ToolsRegionPreset::Front, ToolsRegionPreset::Left, ToolsRegionPreset::Right } )
    {
        if ( preset != ToolsRegionPreset::All )
            ImGui::SameLine();
        // An id of its own for every one of them, or ImGui takes the four for one button and a press on
        // any of them presses the rest
        const auto buttonId = fmt::format( "##ToolsRegion{}", magic_enum::enum_name( preset ) );
        if ( SI::UI::buttonIconicSvg(
                 SI::UI::ButtonType::Option, sToolsRegionIcon( preset ), buttonSize, buttonId.c_str(), buttonSize,
                 sToolsRegionTooltip( preset ).c_str(), nullptr, ImGuiHelpers::IconVAlign::Center, ImGuiKey_None, false,
                 matchedPreset == preset ) )
        {
            setToolsRegionPreset_( preset );
            Logs::info( "Tools region -- {}", magic_enum::enum_name( preset ) );
        }
    }

    // under the presets, which pick it at once, and then tooth by tooth
    drawToolsRegionChart_();
}

void FinalPosPlugin::drawToolsRegionChart_()
{
    auto* chart = ToothChartPlugin::instance();
    if ( !chart || !jawPair_ )
        return;

    const auto selected = selectedMovableTeeth_();
    ToothChartBehavior behavior;
    behavior.styleName = cToolsRegionChartStyle;
    // No ground under a run of teeth here: the chart draws one band over every unbroken run, so a pick
    // of three teeth in a row would come out as one shape and a pick of three apart as three. What is
    // picked is said by the number and the outline of each tooth instead
    behavior.enabled = [this]( const ToothID toothId )
    {
        return sActiveJawsTeeth()[toothId] && DataModel::isToothMovableInFinePos( jawPair_, toothId );
    };
    // What is picked: chart outlines it in colours its style names, at rest and under cursor
    behavior.marked = [&selected]( const ToothID toothId )
    {
        return selected[toothId];
    };
    // Teeth are painted the way chart paints them in its own dialog
    behavior.useStatusColors = true;
    // One tooth in or out, not a run of them: the span of two clicks the selector offers would undo what
    // was picked before every time a third tooth is pressed
    behavior.pressed = [this]( const ToothID toothId )
    {
        const auto jawType = toothId.jawType();
        auto teeth = toolsRegionSelector_.range( jawType );
        teeth.set( toothId, !teeth[toothId] );
        toolsRegionSelector_.setRange( jawType, teeth );
    };

    // Right in dialog, full width
    const float chartWidth = ImGui::GetContentRegionAvail().x;
    chart->drawTeethRow( JawType::Upper, chartWidth, ImGui::GetCursorPos(), behavior );
    chart->drawTeethRow( JawType::Lower, chartWidth, ImGui::GetCursorPos(), behavior );
}

void FinalPosPlugin::applyAiPostProcessing_( const DentalBitset& region, const bool writeHistory )
{
    if ( MLHelpers::getConfig<bool, "technical.FinalPosPlugin.AIPrediction.applyFinalPosAIPostProcessing">() )
    {
        // SP:: we apply post processing for both jaws since AI must be applied for both
        const FinalPosTools::FinalPosToolsParams params{ .writeHistory = writeHistory, .teethRegion = region };
        FinalPosTools::levelingCentralIncisors( *this, params );
        FinalPosTools::closeDiastema( *this, params );
        FinalPosTools::redistribute( directionType_, *this, params );
    }
}

void FinalPosPlugin::runAiFinalPositionPrediction_(
    const std::string& modelId, const DentalBitset& region, const bool predictFromCurrent,
    const bool chargeMeteredAction, std::function<void()> onDone, std::function<void( const std::string& )> onError )
{
    // guard from call task twice when fast forwarding
    auto progressHolder = startProgressHolding_();

    // Every failure of the prediction comes through here, a cancel among them - and a cancel says so on
    // its own, so only the rest stops a run at this step
    auto reportError = [this, onError]( const std::string& msg )
    {
        Logs::error( "{}", msg );
        if ( !isCanceled() )
            failProgress_( msg );
        if ( onError )
            onError( msg );
    };

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
    {
        reportError( "AI Final Position: no active jaw pair." );
        return;
    }

    const int finalStageIndex = DataModel::StageController::instance().getFinal().index;

    // Pass non-movable teeth as `locked_teeth`. Extracted teeth aren't returned by getTeethPresented.
    DentalContainer<std::shared_ptr<DataModel::Tooth>> teeth;
    std::vector<std::string> lockedTeethUniversalIds;
    for ( const auto& toothIt : DataModel::getTeethPresented( jawPair, finalStageIndex, JawType::Unknown ) )
    {
        if ( !toothIt.value() )
            continue;
        const ToothID tid = toothIt.id();
        teeth[tid] = toothIt.value();
        // a tooth outside the region keeps its status; the model is only told it may not move
        if ( !DataModel::isToothMovable( jawPair, tid ) || !region[tid] )
            lockedTeethUniversalIds.push_back( fmt::format( "{:02d}", tid.universal() ) );
    }
    if ( teeth.empty() )
    {
        reportError( "AI Final Position: no teeth to export." );
        return;
    }

    // EK: TODO: maybe send request 2-3 times "from current position" to improve the entire result
    // first "cold" run is ~10 seconds, then 3-4 seconds (without necessity to prepare an archive)

    // Snapshot FinePos-movable teeth on the main thread; the worker uses this bitset (not the live model)
    // to decide which response transforms to apply. Bail early if nothing is movable.
    DentalBitset movableTids;
    for ( const auto& tooth : teeth )
    {
        if ( tooth.value() && DataModel::isToothMovableInFinePos( jawPair, tooth.id() ) )
            movableTids.insert( tooth.id() );
    }
    movableTids = movableTids & region;
    if ( movableTids.count() == 0 )
    {
        reportError( "AI Final Position: no tooth of the region is movable in final position." );
        return;
    }

    // TODO: get rid of preXf by using the ML-prediction service in SI default basis
    // Crown is stored in basis of its own jaw, and upper jaw carries articulation: without it that arch
    // reaches model in pose it stood in before bite was found
    const auto maybeToMlXfs = DataModel::buildJawsToMlBasisXfs( jawPair, DataModel::getMlBasisDirections() );
    if ( !maybeToMlXfs )
    {
        reportError( "AI Final Position: " + maybeToMlXfs.error() );
        return;
    }
    const DataModel::ToMlBasisXfs& toMlXfs = *maybeToMlXfs;

    const std::string sentCaseId = DataModel::Case::instance().getCaseName();

    // Snapshot per-tooth state (and model id / predictFromCurrent) on the main thread so the worker never
    // touches the live model: currentToothXfSnapshot = current positions the prediction is a delta on top of;
    // currentFinalXfSnapshot = previous final xf, used at apply time to skip unchanged teeth.
    const std::string sentModelId = modelId;
    DentalContainer<MR::AffineXf3f> currentToothXfSnapshot;
    DentalContainer<MR::AffineXf3f> currentFinalXfSnapshot;
    for ( const auto& tooth : teeth )
    {
        if ( !tooth.value() )
            continue;
        const ToothID tid = tooth.id();
        currentFinalXfSnapshot[tid] = tooth.value()->getStages().getFinalXf();
        if ( predictFromCurrent )
            currentToothXfSnapshot[tid] = tooth.value()->xf();
    }

    // Run preparation / network I/O in the progress-bar worker thread so the main thread stays responsive.
    // The returned post-processing lambda updates the data model (history, transforms, UI) on the main thread.
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "AI Final Position" ),
        [this, progressHolder, jawPair, teeth, region, movableTids, toMlXfs, sentCaseId, sentModelId,
         predictFromCurrent, chargeMeteredAction, currentToothXfSnapshot, currentFinalXfSnapshot,
         lockedTeethUniversalIds, reportError, onDone]() -> std::function<void()>
        {
            try
            {
                MR::ProgressBar::nextTask( _tr( "AI Final Position" ) );
                MR::ProgressBar::callBackSetProgress( 0.02f );

                // Instrument the two logical phases separately: local archive preparation (tooth sampling,
                // XYZ/zip/base64) and the remote service call (token refresh + POST + long-polling).
                const auto archivePrepStart = std::chrono::steady_clock::now();

                struct ScopedZipCleanup
                {
                    std::filesystem::path requestZip;
                    ~ScopedZipCleanup()
                    {
                        std::error_code cleanupEc;
                        if ( !requestZip.empty() )
                            std::filesystem::remove( requestZip, cleanupEc );
                    }
                };

                // Worker-local result fields, captured by value into the post-processing lambda (the ProgressBar
                // contract guarantees the worker completes before the post-process runs).
                std::string error; // non-empty -> show modal on main thread
                DentalContainer<MR::AffineXf3f> newTeethXf; // transforms to apply on main thread
                DentalBitset changedIds; // ids for history action
                int applied = 0; // number of transforms above identity threshold
                size_t responseTransformsCount = 0; // for warning if none were applied
                size_t preparedTeethCount = 0; // for info log
                std::string tempRootStr; // for info log

                // Builds the main-thread post-processing lambda, snapshotting worker-local state at the point
                // of return; each early-exit returns makePostProcess().
                auto makePostProcess = [&]() -> std::function<void()>
                {
                    return [this, progressHolder, error, region, newTeethXf, changedIds, applied,
                            responseTransformsCount, preparedTeethCount, tempRootStr, reportError, onDone]()
                    {
                        if ( !error.empty() )
                        {
                            reportError( error );
                            return;
                        }

                        // STEP 9: notify model/UI after final transform updates (runs on main thread).
                        if ( applied > 0 )
                        {
                            SCOPED_HISTORY( "AI Final Position" );
                            MR::AppendHistory<FinalPosTools::HistoryActionFinePos>( *this, changedIds );
                            TeethTransforms::updateTeethFinalTransformsInDataModel(
                                DataModel::getActiveJawPair(), newTeethXf );
                            FinalPosTools::updateTeethXf();
                            applyAiPostProcessing_( region );
                        }
                        else if ( responseTransformsCount > 0 )
                        {
                            Logs::warn(
                                "AI Final Position: response had {} transform entries, but none were applied.",
                                responseTransformsCount );
                        }
                        Logs::info(
                            "AI Final Position: prepared {} tooth clouds in {} and applied {} transforms.",
                            preparedTeethCount, tempRootStr, applied );
                        if ( onDone )
                            onDone();
                    };
                };

                // STEP 0: charge the metered action. Done here, on the worker thread, because the request is
                // synchronous and would freeze the UI if issued from the caller; see AI Articulation.
                if ( chargeMeteredAction )
                {
                    const auto& cloudId = DataModel::Case::instance().getCloudCMSId();
                    const auto charged =
                        WebServices::chargeMeteredAction( cloudId, WebServices::MeteredAction::AI_FINAL_POSITION );
                    if ( !charged )
                    {
                        error = charged.error();
                        return makePostProcess();
                    }
                }

                // STEP 1: create temporary working folder for request payload.
                const auto tempFolder = MR::UniqueTemporaryFolder();
                const std::filesystem::path tempRoot = tempFolder;
                tempRootStr = MR::utf8string( tempRoot );
                ScopedZipCleanup cleanup;

                Json::Value basesRoot( Json::objectValue );
                std::vector<ToothID> preparedTids;

                // STEPS 2-3: filter teeth, then run FPS sampling and bases.json entry build in parallel.
                auto toothWorksOpt = FinalPosPredictionUtils::prepareToothWorks(
                    teeth, toMlXfs, predictFromCurrent, currentToothXfSnapshot, error );
                if ( !toothWorksOpt )
                    return makePostProcess();
                std::vector<FinalPosPredictionUtils::ToothWork> toothWorks = std::move( *toothWorksOpt );
                MR::ProgressBar::callBackSetProgress( 0.06f );

                // STEP 4 (serial): write Crown_##.xyz files and merge basesRoot / preparedTids.
                // Serial keeps the merge order stable across runs and avoids unsafe concurrent FS writes in WASM.
                preparedTids.reserve( toothWorks.size() );
                const size_t sampledCount = std::count_if(
                    toothWorks.begin(), toothWorks.end(),
                    []( const FinalPosPredictionUtils::ToothWork& w ) { return w.sampled; } );
                size_t savedCount = 0;
                for ( auto& w : toothWorks )
                {
                    if ( !w.sampled )
                        continue;
                    const std::filesystem::path cloudPath = tempRoot / fmt::format( "Crown_{}.xyz", w.toothKey );
                    if ( const auto saved = MR::PointsSave::toXyz( w.cloud, cloudPath ); !saved.has_value() )
                    {
                        Logs::warn(
                            "AI Final Position: failed to write cloud for tooth {}: {}", w.tid.fdi(), saved.error() );
                        continue;
                    }
                    w.ok = true;
                    basesRoot[w.toothKey] = std::move( w.perTooth );
                    preparedTids.push_back( w.tid );
                    ++savedCount;
                    MR::ProgressBar::callBackSetProgress( 0.06f + 0.04f * float( savedCount ) / float( sampledCount ) );
                }
                MR::ProgressBar::callBackSetProgress( 0.10f );

                if ( preparedTids.empty() )
                {
                    error = "AI Final Position: no crowns were prepared for request.";
                    return makePostProcess();
                }
                preparedTeethCount = preparedTids.size();

                if ( !Utils::FileIO::saveUTF8JsonToFile( basesRoot, tempRoot / "bases.json" ) )
                {
                    error = "AI Final Position: failed to write bases.json.";
                    return makePostProcess();
                }
                MR::ProgressBar::callBackSetProgress( 0.15f );

                // STEP 5: archive tempRoot. Archive contains exactly: Crown_##.xyz and bases.json in zip root.
                cleanup.requestZip = tempRoot.parent_path() / fmt::format( "{}.zip", tempRoot.filename().string() );
                const std::filesystem::path& requestZip = cleanup.requestZip;
                if ( const auto zipRes = MR::compressZip( requestZip, tempRoot, MR::CompressZipSettings{} ); !zipRes )
                {
                    error = fmt::format( "AI Final Position: failed to create request zip: {}", zipRes.error() );
                    return makePostProcess();
                }

                // STEP 6: read zip bytes and build request JSON body { "zip_bytes_b64": <base64> }.
                std::ifstream zipStream( requestZip, std::ios::binary );
                if ( !zipStream )
                {
                    error = "AI Final Position: failed to open request zip for reading.";
                    return makePostProcess();
                }
                std::vector<std::uint8_t> zipBytes(
                    ( std::istreambuf_iterator<char>( zipStream ) ), std::istreambuf_iterator<char>() );

                // Server-side MAX_UPLOAD_BYTES guards the decoded zip; reject early with a specific message
                // instead of letting the request fail with zip_too_large.
                const int maxRequestZipBytesCfg =
                    MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.maxRequestZipBytes">();
                if ( maxRequestZipBytesCfg <= 0 )
                {
                    error = fmt::format(
                        "AI Final Position: configured maxRequestZipBytes must be > 0, got {}.",
                        maxRequestZipBytesCfg );
                    return makePostProcess();
                }
                const std::size_t maxRequestZipBytes = static_cast<std::size_t>( maxRequestZipBytesCfg );
                if ( zipBytes.size() > maxRequestZipBytes )
                {
                    error = fmt::format(
                        "AI Final Position: request zip is {} bytes, exceeds server limit of {} bytes.",
                        zipBytes.size(), maxRequestZipBytes );
                    return makePostProcess();
                }

                // Fresh per click; stable across this call's 202-PROCESSING retries so the server dedupes.
                // (Could derive from an input checksum to cache repeats - see final-pos-ml.md TODO.)
                const std::string idempotencyKey = Utils::Random::generateUuidStr();
                Json::Value requestBody( Json::objectValue );
                requestBody["idempotency_key"] = idempotencyKey;
                requestBody["case_id"] = sentCaseId;
                requestBody["zip_bytes_b64"] = MR::encode64( zipBytes.data(), zipBytes.size() );
                // Omit model_id when the user hasn't picked a specific model: server-side default applies.
                if ( !sentModelId.empty() )
                    requestBody["model_id"] = sentModelId;
                // Always send `locked_teeth` (empty array when nothing is locked) per the API contract.
                Json::Value lockedTeethJson( Json::arrayValue );
                for ( const auto& uniId : lockedTeethUniversalIds )
                    lockedTeethJson.append( uniId );
                requestBody["locked_teeth"] = std::move( lockedTeethJson );

                Json::StreamWriterBuilder writerBuilder;
                writerBuilder["indentation"] = "";
                const std::string requestBodyStr = Json::writeString( writerBuilder, requestBody );

                // case_id and the base64 zip payload are treated as PII -> Sensitive sink for sanitization.
                Logs::Sensitive::info( "AI Final Position: /predict request: {}", requestBodyStr );
                // Raw bytes are now redundantly held in requestBody as base64 - free them to halve peak memory
                // (matters on memory-constrained WASM builds).
                zipBytes.clear();
                zipBytes.shrink_to_fit();

                const auto archivePrepDurationMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                                       std::chrono::steady_clock::now() - archivePrepStart )
                                                       .count();
                Logs::info( "AI Final Position: archive preparation took {} ms.", archivePrepDurationMs );
                MR::ProgressBar::callBackSetProgress( 0.25f );

                // STEP 7: POST to /predict with long-polling (200 = done, 202 = retry).
                // Fetch a fresh bearer token once; its TTL outlives the retry budget.
                const auto serviceStart = std::chrono::steady_clock::now();
                const auto accessToken = WebServices::WebAuthorization::instance().getAccessTokenRefreshIfNeeded();
                if ( !accessToken )
                {
                    error = fmt::format( "AI Final Position: failed to obtain access token: {}", accessToken.error() );
                    return makePostProcess();
                }

                const std::string authHeader = "Bearer " + accessToken.value();

                const std::string aiFinalPosPredictPath =
                    MLHelpers::getConfig<std::string, "technical.FinalPosPlugin.AIPrediction.predictPath">();
                const std::string predictUrl =
                    WebServices::getEnvironment().webConfigurationServiceUrl + aiFinalPosPredictPath;

                // Retry loop: 200 -> break, 202 -> wait + retry with the same idempotency_key, errors -> report.
                // Backend typically completes within ~10 s; the timeout budget gives ~3x margin.
                const std::chrono::milliseconds PREDICT_POLL_INTERVAL{
                    MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.predictPollIntervalMs">() };
                const std::chrono::milliseconds PREDICT_TIMEOUT{
                    MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.predictTimeoutMs">() };
                const std::chrono::milliseconds PREDICT_CANCEL_POLL_INTERVAL{
                    MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.predictCancelPollIntervalMs">() };
                const int httpSessionTimeoutMs =
                    MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.httpSessionTimeoutMs">();
                if ( PREDICT_POLL_INTERVAL.count() <= 0 || PREDICT_TIMEOUT.count() <= 0 ||
                     PREDICT_CANCEL_POLL_INTERVAL.count() <= 0 || httpSessionTimeoutMs <= 0 )
                {
                    error = fmt::format(
                        "AI Final Position: invalid polling config (pollIntervalMs={}, timeoutMs={}, cancelPollIntervalMs={}, httpSessionTimeoutMs={}); all must be > 0.",
                        PREDICT_POLL_INTERVAL.count(), PREDICT_TIMEOUT.count(), PREDICT_CANCEL_POLL_INTERVAL.count(),
                        httpSessionTimeoutMs );
                    return makePostProcess();
                }

                // Pseudo-progress while polling: interpolate start..end over elapsed/timeout so the bar isn't
                // stuck while waiting for inference. Final 0.95-1.0 is reserved for response parsing.
                const float kPollProgressStart = 0.25f;
                const float kPollProgressEnd = 0.95f;
                const auto pollProgressBaseTime = std::chrono::steady_clock::now();
                const auto reportPollProgress = [&]()
                {
                    const auto elapsed = std::chrono::steady_clock::now() - pollProgressBaseTime;
                    const float frac = std::clamp(
                        std::chrono::duration<float>( elapsed ).count() /
                            std::chrono::duration<float>( PREDICT_TIMEOUT ).count(),
                        0.0f, 1.0f );
                    MR::ProgressBar::callBackSetProgress(
                        kPollProgressStart + frac * ( kPollProgressEnd - kPollProgressStart ) );
                };

                Json::Value predictResponse;
                const auto pollDeadline = pollProgressBaseTime + PREDICT_TIMEOUT;
                static const std::vector<int> kPredictAcceptedCodes{ 200, 202 };
                for ( int attempt = 1;; ++attempt )
                {
                    if ( MR::ProgressBar::isCanceled() )
                    {
                        cancelProgress_();
                        error = MR::stringOperationCanceled();
                        return makePostProcess();
                    }
                    reportPollProgress();

                    MR::WebRequest req( predictUrl );
                    req.setMethod( MR::WebRequest::Method::Post );
                    req.setHeaders( {
                        { "Content-Type", "application/json" },
                        { "Authorization", authHeader },
                    } );
                    req.setBody( requestBodyStr );
                    req.setLogName( "AI Final Position /predict" );
                    // waited for on this task's thread: a synchronous request would run as a synchronous XHR on the
                    // browser's thread in wasm, deaf to Cancel, and hang for good when the network drops
                    const auto rawResp = WebServices::sendRequestAndWait(
                        std::move( req ),
                        { .timeoutMs = httpSessionTimeoutMs,
                          .isCanceled = [] { return MR::ProgressBar::isCanceled(); } } );
                    if ( MR::ProgressBar::isCanceled() )
                    {
                        cancelProgress_();
                        error = MR::stringOperationCanceled();
                        return makePostProcess();
                    }

                    // parseResponseWithRequiredCodes rejects transport errors (code == 0), 4xx, 5xx, and anything
                    // not in { 200, 202 } with an already-formatted error message.
                    const auto parseRes = WebServices::parseResponseWithRequiredCodes( rawResp, kPredictAcceptedCodes );
                    if ( !parseRes )
                    {
                        error = fmt::format( "AI Final Position: /predict failed: {}", parseRes.error() );
                        return makePostProcess();
                    }

                    const int httpCode = rawResp["code"].asInt();
                    Json::Value body = FinalPosPredictionUtils::extractWebRequestBody( rawResp );

                    if ( httpCode == 200 )
                    {
                        const auto serviceDurationMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                                           std::chrono::steady_clock::now() - serviceStart )
                                                           .count();
                        Logs::info(
                            "AI Final Position: /predict service call took {} ms ({} polling attempts).",
                            serviceDurationMs, attempt );
                        // Response is small (transforms only, no payload). Log via Sensitive sink because
                        // the body echoes case_id and the prediction id.
                        Logs::Sensitive::info( "AI Final Position: /predict 200 response: {}", body.toStyledString() );
                        predictResponse = std::move( body );
                        break;
                    }
                    else if ( httpCode != 202 )
                    {
                        // parseResponseWithRequiredCodes already restricted to {200, 202}; this branch
                        // should be unreachable. Fail loudly if the invariant is ever broken.
                        error = fmt::format( "AI Final Position: unexpected HTTP code {} from /predict.", httpCode );
                        return makePostProcess();
                    }

                    // httpCode == 202 PROCESSING
                    const std::string status =
                        ( body.isObject() && body.isMember( "status" ) && body["status"].isString() )
                        ? body["status"].asString()
                        : std::string{};
                    Logs::info(
                        "AI Final Position: /predict 202 (status='{}'), attempt {}, retry in {} ms.",
                        status.empty() ? "<empty>" : status, attempt, PREDICT_POLL_INTERVAL.count() );

                    if ( std::chrono::steady_clock::now() >= pollDeadline )
                    {
                        error = fmt::format(
                            "AI Final Position: /predict still PROCESSING after {} ms; try again later.",
                            PREDICT_TIMEOUT.count() );
                        return makePostProcess();
                    }

                    // Sleep in short slices so the user can cancel without waiting the full interval.
                    const auto sleepUntil = std::chrono::steady_clock::now() + PREDICT_POLL_INTERVAL;
                    while ( std::chrono::steady_clock::now() < sleepUntil )
                    {
                        if ( MR::ProgressBar::isCanceled() )
                        {
                            cancelProgress_();
                            error = MR::stringOperationCanceled();
                            return makePostProcess();
                        }
                        reportPollProgress();
                        std::this_thread::sleep_for(
                            std::min<std::chrono::milliseconds>(
                                PREDICT_CANCEL_POLL_INTERVAL,
                                std::chrono::duration_cast<std::chrono::milliseconds>(
                                    sleepUntil - std::chrono::steady_clock::now() ) ) );
                    }
                }
                MR::ProgressBar::callBackSetProgress( kPollProgressEnd );

                // STEP 8: validate the /predict response and extract teeth + rotation mode.
                const auto validatedResponse = FinalPosPredictionUtils::validatePredictResponse(
                    predictResponse, idempotencyKey, sentCaseId, error );
                if ( !validatedResponse )
                    return makePostProcess();
                const std::string& rotationMode = validatedResponse->rotationMode;
                const Json::Value& teethNode = *validatedResponse->teethNode;
                const auto toothKeys = teethNode.getMemberNames();
                responseTransformsCount = toothKeys.size();

                for ( const auto& toothKey : toothKeys )
                {
                    const Json::Value& xfNode = teethNode[toothKey];
                    if ( !xfNode.isObject() )
                    {
                        Logs::error( "AI Final Position: invalid transform node for key '{}'.", toothKey );
                        continue;
                    }

                    const ToothID tid = FinalPosPredictionUtils::parseToothIdFromKey( toothKey );
                    if ( !tid.isValid() )
                        continue;

                    if ( !movableTids[tid] )
                    {
                        Logs::warn(
                            "AI Final Position: response includes tooth {} that this run may not move (locked in fine position or outside the region); skipping.",
                            tid.fdi() );
                        continue;
                    }

                    std::optional<MR::AffineXf3f> parsedXf;
                    if ( rotationMode == "quat" )
                        parsedXf = FinalPosPredictionUtils::parseQuatXf( xfNode, toothKey );
                    else if ( rotationMode == "matrix" )
                        parsedXf = FinalPosPredictionUtils::parseMatrixXf( xfNode, toothKey );
                    else
                    {
                        // validatePredictResponse already rejects unsupported modes, so this branch
                        // should be unreachable; fail loudly if invariant is ever broken.
                        Logs::error(
                            "AI Final Position: unexpected output_rotation_mode '{}' for key '{}'.", rotationMode,
                            toothKey );
                        continue;
                    }
                    if ( !parsedXf )
                        continue;
                    MR::AffineXf3f finalXf = *parsedXf;

                    // Back out of the ML basis of this tooth's own jaw: XF_jaw = M^-1 * XF_ml * M.
                    // Predict-from-current returns a delta on currentToothXf, so compose it with the snapshot below.
                    const MR::AffineXf3f& toMl = toMlXfs( tid );
                    finalXf = toMl.inverse() * finalXf * toMl;
                    if ( predictFromCurrent )
                    {
                        if ( !currentToothXfSnapshot.index()[tid] )
                        {
                            Logs::warn(
                                "AI Final Position: response includes tooth {} not in current-position snapshot; skipping.",
                                tid.fdi() );
                            continue;
                        }
                        finalXf = finalXf * currentToothXfSnapshot[tid];
                    }

                    // Compare against snapshot of previous final xf rather than reading the live data model
                    // from this worker thread. If the tooth wasn't in the snapshot at all, treat it as changed.
                    const bool unchanged =
                        currentFinalXfSnapshot.index()[tid] && currentFinalXfSnapshot[tid] == finalXf;
                    if ( !unchanged )
                    {
                        newTeethXf[tid] = finalXf;
                        changedIds.insert( tid );
                        ++applied;
                    }
                }

                MR::ProgressBar::callBackSetProgress( 1.0f );
                return makePostProcess();
            }
            catch ( const std::exception& e )
            {
                // A throw must not escape: ProgressBarImpl::tryRun_ would drop our post-process so onDone/onError
                // never fire (headless batch hangs). Convert to an onError post-process so the caller gets a callback.
                return [reportError, progressHolder, msg = std::string( e.what() )]()
                {
                    reportError( fmt::format( "AI Final Position: unexpected error: {}", msg ) );
                };
            }
            catch ( ... )
            {
                return [reportError, progressHolder]()
                {
                    reportError( std::string( "AI Final Position: unknown error during prediction." ) );
                };
            }
        },
        1 );
}

DentalBitset FinalPosPlugin::movableTeethOfActiveJaws_() const
{
    if ( !jawPair_ )
        return {};

    // The jaws being worked on, which may be both of them
    DentalBitset activeTeeth;
    for ( const auto jawType : activeJawTypes_() )
        activeTeeth = activeTeeth | DataModel::getTeethIds( jawPair_, jawType );
    return DataModel::getTeethIdsMovableInFinePos( jawPair_ ) & activeTeeth;
}

DentalBitset FinalPosPlugin::teethPastLimits_() const
{
    DentalBitset result;
    for ( const auto toothId : movableTeethOfActiveJaws_() )
    {
        const auto delta = TeethTransforms::getToothDeltaTransform(
            jawPair_, toothId, TeethTransforms::ToothTransformDeltaMode::InitialToFinal );
        if ( !TeethTransforms::checkTreatmentRestrictions( delta, jawPair_->getTreatmentRestrictions()[toothId] )
                  .empty() )
            result.insert( toothId );
    }
    return result;
}

void FinalPosPlugin::onFixupParameters_()
{
    MR::AppendHistory<FinalPosTools::HistoryActionFinePos>( *this, DataModel::getTeethIdsMovableInFinePos( jawPair_ ) );

    DentalContainer<MR::AffineXf3f> newTeethXf;
    for ( const auto toothId : movableTeethOfActiveJaws_() )
    {
        auto fixedDelta = TeethTransforms::fixupTransform(
            TeethTransforms::getToothDeltaTransform(
                jawPair_, toothId, TeethTransforms::ToothTransformDeltaMode::InitialToFinal ),
            jawPair_->getTreatmentRestrictions()[toothId] );

        newTeethXf[toothId] = TeethTransforms::addToothDeltaTransform(
            jawPair_, toothId, TeethTransforms::ToothTransformDeltaMode::InitialToFinal, fixedDelta );
    }
    TeethTransforms::updateTeethFinalTransformsInDataModel( jawPair_, newTeethXf );
}

void FinalPosPlugin::resetTeethToInitialState_() const
{
    isUpdateEnabled_ = false;

    // Selected teeth alone, each back to two stages of its own - as extraction of a tooth resets it;
    // stages of case and other teeth stay as they are
    const DentalBitset teethIds = selectedMovableTeeth_();
    const auto arches = sArchesOfTeeth( jawPair_, teethIds );

    std::vector<std::shared_ptr<MR::HistoryAction>> historyActions{
        std::make_shared<SI::HistoryActions::TeethStagesChanged>( teethIds ),
        std::make_shared<SI::HistoryActions::TeethStatusChanged>( teethIds ) };
    for ( const auto& [jawType, arch] : arches )
        historyActions.push_back( std::make_shared<SI::HistoryActions::ArchChanged>( arch, arch->getArchForm() ) );
    MR::AppendHistory<MR::CombinedHistoryAction>(
        std::string( _t( "Reset selected teeth to initial position" ) ), std::move( historyActions ) );

    DataModel::resetTeethStages( jawPair_, teethIds );
    ToothChartUtils::resetExtractedOnStageTeethStatus( jawPair_, teethIds );
    switchToFinalStage();

    // Set contact distance rescales the stored arch, so left alone it no longer passes through the reset teeth
    const int finalStageIndex = DataModel::StageController::instance().getFinal().index;
    for ( const auto& [jawType, arch] : arches )
        sLayArchThroughTeeth( jawPair_, jawType, arch, finalStageIndex );

    isUpdateEnabled_ = true;
}

void FinalPosPlugin::onPressResetButton_()
{
    // Guides, colors and movement table recount themselves on TeethStagingChanged the reset sends
    resetTeethToInitialState_();
    // Selection stays: same teeth may be worked on right away
    recreateActiveArchShapeWidget_();
}

void FinalPosPlugin::updateAfterHistory( const DentalBitset* /*tids*/ /*= nullptr*/ )
{
    glowDirty_ = true; // undo may have swapped a glowing object with its history copy
}

void FinalPosPlugin::switchToInitialStage() const
{
    auto& stageController = DataModel::StageController::instance();
    (void)DataModel::StageController::instance().switchTo( stageController.getInitial() );
}

void FinalPosPlugin::switchToFinalStage() const
{
    // Teeth of bite jump stage are final ones, so final position is edited there too
    (void)DataModel::StageController::instance().switchToFinal( true );
}

void FinalPosPlugin::autoLeveling_( ToothID id, bool writeHistory )
{
    FinalPosTools::leveling( *this, id, { .writeHistory = writeHistory } );
}

std::unique_ptr<ArchShapeWidgetMenuData> FinalPosPlugin::makeArchShapeWidgetMenuData_()
{
    static const auto teethGetter = []( const std::shared_ptr<DataModel::JawPair>& jawPair,
                                        const JawType jawType ) -> DentalContainer<std::shared_ptr<DataModel::Tooth>>
    {
        return DataModel::getTeeth( jawPair, jawType );
    };

    static const auto changesApplyCallback = []( const std::shared_ptr<DataModel::Arch>& arch,
                                                 const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
                                                 const std::shared_ptr<IArchForm>& prevArchForm,
                                                 const DentalContainer<MR::AffineXf3f>&,
                                                 const DentalContainer<MR::AffineXf3f>& newTeethXf )
    {
        MR::AppendHistory<MR::CombinedHistoryAction>(
            std::string( _t( "Arch and final stage XF changed" ) ),
            std::vector<std::shared_ptr<MR::HistoryAction>>{
                std::make_shared<SI::HistoryActions::ArchChanged>( arch, prevArchForm ),
                std::make_shared<FinalPosTools::HistoryActionFinePos>( *FinalPosPlugin::instance(), teeth.index() ) } );

        TeethTransforms::updateTeethFinalTransformsInDataModel( DataModel::getActiveJawPair(), newTeethXf );
    };

    static const auto onDestroy = []( const std::shared_ptr<DataModel::Arch>& arch )
    {
        MR::FilterHistoryByCondition(
            [arch]( const std::shared_ptr<MR::HistoryAction>& action ) -> bool
            {
                if ( const auto selfTypeAction = std::dynamic_pointer_cast<MR::CombinedHistoryAction>( action ) )
                {
                    for ( const auto& subAction : selfTypeAction->getStack() )
                    {
                        if ( const auto archAction =
                                 std::dynamic_pointer_cast<SI::HistoryActions::ArchChanged>( subAction ) )
                        {
                            if ( archAction->getArch() == arch )
                            {
                                return true;
                            }
                        }
                    }
                }
                return false;
            } );
    };

    const auto getMovableIds = [this]( const JawType jawType )
    {
        return FinalPosTools::movableTeeth( jawType, { .teethRegion = selectedMovableTeeth_() } );
    };

    const auto placeTeethByArch = [this](
                                      const std::shared_ptr<IArchForm>& archForm, const JawType jawType,
                                      const ArchUtils::MovementType movementType, const DentalBitset& movable )
    {
        FinalPosTools::placeTeethByArch( *this, jawPair_, archForm, jawType, movementType, { .teethRegion = movable } );
    };

    return std::make_unique<ArchShapeWidgetMenuData>( ArchShapeWidgetMenuData{
        .archShapeWidgets = archShapeWidgets_,
        .viewer = viewer,
        .teethGetter = teethGetter,
        .changesApplyCallback = changesApplyCallback,
        .onDestroy = onDestroy,
        .getTeethXf = FinalPosTools::finalTransforms,
        .getInitialTeethXf = FinalPosTools::initialTransforms,
        .getMovable = getMovableIds,
        .placeTeethByArch = placeTeethByArch,
        .archType = archType_,
        .jawType = activeJawType_ } );
}

void FinalPosPlugin::startMoveUnitWithHistoryPoint_(
    const std::shared_ptr<DataModel::Tooth>& toothObj, std::shared_ptr<MR::HistoryAction> widgetHistoryState )
{
    auto id = toothObj->getToothID();
    if ( autoLevelingCheckBoxOn_ )
    {
        levelingByToothId_ = id;
    }

    historySaveVector_.clear();

    if ( widgetHistoryState )
    {
        historySaveVector_.push_back( widgetHistoryState );
    }
    const auto& jawPair = DataModel::getActiveJawPair();
    historySaveVector_.push_back(
        std::make_shared<FinalPosTools::HistoryActionFinePos>(
            *this, DataModel::getTeethIds( jawPair, id.jawType() ) ) );
}

void FinalPosPlugin::saveHistoryPoint_()
{
    SCOPED_HISTORY( autoLevelingCheckBoxOn_ ? "Leveling" : "Move tooth" );
    for ( size_t i = 0; i < historySaveVector_.size(); i++ )
    {
        MR::AppendHistory( historySaveVector_[i] );
    }
    historySaveVector_.clear();
}

void FinalPosPlugin::toggleJawVisibilityWithCamera_( const JawType activeJawType )
{
    if ( activeJawType == JawType::Upper )
    {
        MR::RibbonSchemaHolder::schema()
            .items.find( PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Bottom ) )
            ->second.item->action();
    }
    else
    {
        MR::RibbonSchemaHolder::schema()
            .items.find( PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Top ) )
            ->second.item->action();
    }
}

void FinalPosPlugin::setVisibilityOnJawTypeSwitch_( const JawType activeJawType )
{
    if ( activeJawType_ == activeJawType )
    {
        // Do not do anything in case of active jaw setup;
        return;
    }
    // Both of them chosen is no jaw to turn the camera to, and neither is it a jaw to hide the other from
    if ( activeJawType == JawType::Unknown )
        return;
    if ( Visibility::isJawVisible( DataModel::getActiveJawPair(), activeJawType, viewer->viewport().id ) )
    {
        // Do not do anything in case of selected jaw already visible
        return;
    }

    if ( MLHelpers::getConfig<bool, "technical.FinalPosPlugin.ChangeViewAfterSwitchJaw">() )
    {
        toggleJawVisibilityWithCamera_( activeJawType );
    }
    else
    {
        Visibility::toggleJawVisibility( DataModel::getActiveJawPair(), viewer->viewport().id );
    }
}

void FinalPosPlugin::setActiveJaw( const JawType activeJawType )
{
    if ( activeJawType_ == activeJawType )
    {
        return;
    }

    setVisibilityOnJawTypeSwitch_( activeJawType );

    activeJawType_ = activeJawType;

    recreateActiveArchShapeWidget_();
}

void FinalPosPlugin::recreateActiveArchShapeWidget_()
{
    const std::shared_ptr<TeethArchShapeWidget> oldArchShapeWidget =
        archShapeWidgets_.contains( activeJawType_ ) ? archShapeWidgets_[activeJawType_] : nullptr;
    archShapeWidgets_.clear();
    if ( oldArchShapeWidget )
    {
        const auto& jawPair = DataModel::getActiveJawPair();
        const auto archShapeWidgetMenuData = makeArchShapeWidgetMenuData_();
        const auto newArchShapeWidget = makeArchShapeWidget(
            *archShapeWidgetMenuData, archShapeWidgetMenuData->teethGetter( jawPair, activeJawType_ ), jawPair );
        archShapeWidgets_[activeJawType_] = newArchShapeWidget;
        // Declines on a jaw too small to fit an arch, and then there is nothing to carry settings to.
        if ( !newArchShapeWidget )
            return;

        if ( oldArchShapeWidget->isAngleArchEnabled() )
        {
            newArchShapeWidget->setAngleArchEnabled( true );
        }
        if ( oldArchShapeWidget->isShowPlane() )
        {
            newArchShapeWidget->setShowPlane( true );
        }
        newArchShapeWidget->setNumberOfShapeControls( oldArchShapeWidget->getNumberOfShapeControls() );
    }
}

JawType FinalPosPlugin::getActiveJaw()
{
    return activeJawType_;
}

MR_REGISTER_RIBBON_ITEM( FinalPosPlugin )
