#include "PonticSetupPlugin.h"

#include "PonticPositioner.h"
#include "PonticSetupPluginHistoryAction.h"

#include "SmileInspectorPlugins/FinalPosPlugin.h"
#include "SmileInspectorPlugins/FinalPosTools.h"
#include "SmileInspectorPlugins/LibrarySelector.h"

#include "SmileInspectorCommonPlugins/AnimationPlugin.h"
#include "SmileInspectorCommonPlugins/AppStatePlugin.h"
#include "SmileInspectorCommonPlugins/ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "SmileInspectorCommonPlugins/HistoryActions.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/StageRangeWidget.h"
#include "SmileInspectorCommonPlugins/ToothAxes.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/ColorTeeth.h"
#include "SmileInspectorBasicUtils/PlatformUI.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/Pontic.h"
#include "DataModel/Pontics.h"
#include "DataModel/TeethTransforms.h"

#include "MRMesh/MRChangeMeshAction.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRUITestEngine.h"

// #pragma optimize( "", off )

namespace
{
static PonticSetupPlugin* sInstance;
// Empty result means the pontic may be positioned; otherwise the text explains what blocks it and is
// shown above the disabled dialog content.
std::string ponticPositioningBlockReason()
{
    FinalPosPlugin* finalPosPlugin = FinalPosPlugin::instance();
    if ( finalPosPlugin && finalPosPlugin->isActive() )
        if ( !DataModel::StageController::instance().isFinalActive() )
            return s_tr( "All positioning disabled. Select Final position to adjust it." );

    if ( AnimationPlugin::instance()->isAnimatingActive() )
        return s_tr( "All positioning disabled. Stop the animation to adjust the pontic." );

    return {};
}

std::string ponticDeletionBlockReason()
{
    if ( AnimationPlugin::instance()->isAnimatingActive() )
        return s_tr( "Stop the animation to delete a pontic." );
    return {};
}

bool isFinalPosModifiable()
{
    return ponticPositioningBlockReason().empty();
}
bool allowMovePontic()
{
    if ( !sInstance )
    {
        return false;
    }
    bool isStaging = AppState::getWorkflowMode() == AppState::WorkflowMode::Staging;
    bool isFinalPosition = AppState::getWorkflowMode() == AppState::WorkflowMode::FinalPosition;
    return isStaging || isFinalPosition || sInstance->isEnabled();
}
} // namespace

struct PonticSetupPluginStyle : public BaseDialogStyle
{
    PonticSetupPluginStyle()
    {
        dialogWidth_ = MLHelpers::getConfig<float, "technical.Plugins.PonticSetupPlugin.DialogStyle.dialogWidth">();
    }
};

PonticSetupPlugin::PonticSetupPlugin() : SmileBasePlugin( "Pontic Setup" )
{
    sInstance = this;
}

PonticSetupPlugin::~PonticSetupPlugin()
{}

PonticSetupPlugin* PonticSetupPlugin::instance()
{
    return sInstance;
}

void PonticSetupPlugin::init( MR::Viewer* _viewer )
{
    MR::ViewerPlugin::init( _viewer );
    onStartPositioning_();
}

void PonticSetupPlugin::shutdown()
{
    onStopPositioning_();
    MR::ViewerPlugin::shutdown();
}

void PonticSetupPlugin::createDialogStyle_()
{
    style_ = std::make_unique<PonticSetupPluginStyle>();
}

void PonticSetupPlugin::deletePontic_( const std::shared_ptr<DataModel::Pontic>& pontic )
{
    // the confirmation is answered frames later: the pontic may be gone and an animation started by then
    const auto jawPair = DataModel::getActiveJawPair();
    if ( pontic && DataModel::getTooth( jawPair, pontic->getToothID() ) == pontic &&
         ponticDeletionBlockReason().empty() )
    {
        Logs::info( "Delete pontic {}", pontic->getToothID().fdi() );
        MR::AppendHistory<RemovePontic>( pontic, *this );
        updateComboLists_();
    }
}

void PonticSetupPlugin::askToDeletePontic_( const std::shared_ptr<DataModel::Pontic>& pontic )
{
    if ( !pontic )
        return;

    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::YesNo,
          .name = s_tr( "Delete pontic" ),
          .texts = { fmt::format( f_tr( "Delete pontic on tooth {}?" ), pontic->getToothID().linkedLabel() ) },
          .okYesCallback = [this, pontic]() { deletePontic_( pontic ); },
          .yesButtonName = s_tr( "Delete" ),
          .noButtonName = s_tr( "Cancel" ) } );
}

void PonticSetupPlugin::addHistory_()
{
    {
        SCOPED_HISTORY( _t( "Pontic added" ) );
    }
}

void PonticSetupPlugin::load_()
{
    SET_BUSY_BLOCK
    if ( toothIdx_ < 0 || toothIdx_ >= int( libraryToothIds_.size() ) || toothAssignIdx_ < 0 ||
         toothAssignIdx_ >= int( assignableToothIds_.size() ) )
        return;
    const ToothID unitId = libraryToothIds_[toothIdx_];
    const ToothID assignedToothId = assignableToothIds_[toothAssignIdx_];

    std::shared_ptr<DataModel::Library> library;

    // If loaded to actual select change
    if ( usedLibraryIndex_ < 0 )
    {
        Logs::warn( "Load default library due to index less than 0" );
        library = Libraries::getLibrary( DataModel::getActiveCaseType() );
    }
    else
    {
        library = Libraries::LibrariesTeeth::instance().getLibraryFromPath(
            availableLibrariesForCurrentCase_[usedLibraryIndex_].path );
    }

    if ( !library )
        Logs::error( "PonticSetupPlugin :: Unable to load library" );
    if ( const auto& libTooth = DataModel::getTooth( library, unitId ) )
    {
        if ( auto pontic = DataModel::Pontic::fromTooth( libTooth ) )
        {
            const ToothID assignId = ToothID::fromToothIndexAndBitIndex( assignedToothId.toothIndex(), 1 );
            pontic->setToothID( assignId );
            Logs::info( "assignId = {}", assignId.fdi() );
            std::string ponticName = DataModel::Pontic::TypeName();
            ponticName += " " + std::to_string( assignId.linkedFdi() ); // a saved name must not follow the UI notation
            pontic->setName( ponticName );

            SCOPED_HISTORY( "Add Pontic" );
            if ( replaceTheTooth_ )
            {
                if ( const auto& replaceTooth = DataModel::getTooth( DataModel::getActiveJawPair(), assignedToothId ) )
                {
                    bool isFinal = DataModel::StageController::instance().isFinalActive();
                    const int currentStage = isFinal ? 0 : DataModel::getActiveStageIndex();

                    std::optional<DataModel::ToothChart::StatusData> data =
                        DataModel::ToothChart::StatusData{ currentStage };

                    SI::HistoryActions::changeToothStatusWithHistory(
                        DataModel::getActiveJawPair(), assignedToothId, ToothChartStatus::Extracted, data );
                }
            }

            pontic_ = pontic;
            MR::AppendHistory<AddPontic>( pontic_, *this );
            pontic_->setVisible( true );
            Coloring::setColorToothDefault( pontic_ );
            pontic_->getStages().initStages();
            PonticPositioner::initPositionAndStaging( pontic_ );
            stageStart_ = 0;
            stageEnd_ = DataModel::StageController::instance().count( pontic_->getJawType() );

            onActivatePontic_( true ); // a new pontic was added to the model

            if ( const auto jawPair = DataModel::getActiveJawPair() )
                for ( const auto jawType : DataModel::getActiveJawTypes() )
                    if ( const auto& jaw = DataModel::getJaw( jawPair, jawType ) )
                        jaw->setVisible( jawType == pontic_->getJawType() );
        }
    }
}

std::string PonticSetupPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();
    if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair() ); !checkTeethExists )
        return checkTeethExists.error();

    if ( const auto checkTeethLibraryAvailable =
             Libraries::checkTeethLibraryForCaseTypeAvailable( DataModel::getActiveCaseType() );
         !checkTeethLibraryAvailable )
        return checkTeethLibraryAvailable.error();

    return {};
}

bool PonticSetupPlugin::onSmilePluginEnable_()
{
    replaceTheTooth_ = MLHelpers::getConfig<bool, "technical.Plugins.PonticSetupPlugin.ReplaceTheToothDefault">();
    updateComboLists_();

    availableLibrariesForCurrentCase_ =
        Libraries::LibrariesTeeth::instance().getAvailableLibrariesForCaseType( DataModel::getActiveCaseType() );

    // the library the case type opens with, found by name: files from disk may come first in the list
    const auto defaultName = Libraries::LibrariesTeeth::instance().defaultLibraryName( DataModel::getActiveCaseType() );
    const auto it =
        std::ranges::find( availableLibrariesForCurrentCase_, defaultName, &Libraries::LibraryFileInfo::name );
    usedLibraryIndex_ =
        it != availableLibrariesForCurrentCase_.end() ? int( it - availableLibrariesForCurrentCase_.begin() ) : 0;

    MR::HistoryStore::getViewerInstance()->clear();
    pontic_.reset();
    if ( auto expCompass = ExperimentalCompassPlugin::instance() )
    {
        if ( auto obj = expCompass->getPickedObject() )
        {
            if ( auto pontic = checkIfPickedObjectIsPontic_( std::dynamic_pointer_cast<MR::VisualObject>( obj ) ) )
            {
                pontic_ = pontic;
                onActivatePontic_( false ); // just picking up the already selected pontic
            }
        }
    }
    return true;
}

void PonticSetupPlugin::onPluginEnable_()
{
    if ( auto expCompass = ExperimentalCompassPlugin::instance() )
        PluginsManager::activatePlugin( expCompass );
}

void PonticSetupPlugin::onPluginDisable_()
{
    if ( auto expCompass = ExperimentalCompassPlugin::instance() )
        if ( !expCompass->isAvailable() )
            expCompass->enable( false );
}

void PonticSetupPlugin::visibilityOnEnable_()
{
    auto jawPair = DataModel::getActiveJawPair();
    Visibility::hideAll( jawPair );
    Visibility::setTeethTreesVisible( true, jawPair );
    Visibility::setPonticsTreesVisible( true, jawPair );
}

bool PonticSetupPlugin::onSmilePluginDisable_()
{
    pontic_.reset();
    ponticAwaitingCompass_.reset();
    return true;
}

void PonticSetupPlugin::onStartPositioning_()
{
    if ( auto expCompass = ExperimentalCompassPlugin::instance() )
    {
        ExperimentalCompassPlugin::SetupObject object;
        object.availableCompassCallback = [this]()
        {
            if ( allowMovePontic() )
                return std::string();
            return fmt::format( f_tr( "Allow moving pontics in Final Position, in Staging and in {}", name() ) );
        };
        object.pick = [this]( const std::shared_ptr<MR::Object>& obj ) -> bool
        {
            if ( !isFinalPosModifiable() )
                return false;
            if ( !allowMovePontic() )
                return false;

            if ( auto vobj = std::dynamic_pointer_cast<MR::VisualObject>( obj ) )
                return bool( checkIfPickedObjectIsPontic_( vobj ) );
            return false;
        };
        object.keepControlsOrientationCallback = []( const std::shared_ptr<MR::Object>& obj )
        {
            return obj->asType<DataModel::Pontic>() && !TeethTransforms::axesTurnWithTooth( ToothAxes::get() );
        };
        object.setupCompassCallback = [this]( std::shared_ptr<MR::Object> obj, MR::Box3f& box, MR::AffineXf3f& xf )
        {
            if ( auto toothObj = std::dynamic_pointer_cast<DataModel::Pontic>( obj ) )
            {
                const auto& crownOption = toothObj->getCrownFaces();
                const auto axes = ToothAxes::get();
                xf = TeethTransforms::getToothCompassXf( DataModel::getJawPairFromChild( obj ), *toothObj, axes );

                if ( crownOption )
                {
                    const auto& current_box = toothObj->meshPtr()->computeBoundingBox( &*crownOption );
                    // centre of pontic is that of its crown, as compass always stood
                    if ( axes.origin == TeethTransforms::ToothMovementBasisOrigin::Center )
                        xf.b = toothObj->worldXf()( current_box.center() );
                    MR::Vector3f size = current_box.size();
                    box.min = MR::Vector3f{} - size / 2.f;
                    box.max = box.min + size;
                }
                else
                {
                    MR::Vector3f size = box.size();
                    box.min = MR::Vector3f{} - size / 2.f;
                    box.max = box.min + size;
                }
                // The callback also fires on every xf change of the held object, so activate only on a
                // real change of the pontic - otherwise the combo lists are rebuilt every frame.
                if ( isEnabled() && pontic_ != toothObj )
                {
                    pontic_ = toothObj;
                    scrollToSelectedRow_ = true;
                    onActivatePontic_( false );
                }
            }
        };
        object.setupCompassScalingAllowedCallback = []( std::shared_ptr<MR::Object> obj )
        {
            const auto dental = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( obj );
            return dental && dental->allowsScalingXf();
        };
        object.historyEnabled = false;
        registeredCompassObject_ = expCompass->registerObject( object );

        compassConnection_ = expCompass->signal.connect(
            [this]( const CompassEvent& event )
            {
                const auto data = (const CompassEventData*)event.data();
                if ( !data || !data->picked || data->picked.key != registeredCompassObject_ )
                    return;

                const auto pontic = std::dynamic_pointer_cast<DataModel::Pontic>( data->picked.obj );
                if ( !pontic )
                    return;

                if ( event.type() == CompassEvent::Type::StartModify )
                {
                }
                else if ( event.type() == CompassEvent::Type::ProcessModify )
                {
                    DentalBitset teethIds;
                    teethIds.insert( pontic->getToothID() );

                    const auto& alsoModifiedObjects =
                        ( (const CompassEventProcessModifyData*)event.data() )->alsoModifiedObjects;
                    for ( auto& alsoModifiedObj : alsoModifiedObjects )
                    {
                        if ( auto tooth = std::dynamic_pointer_cast<DataModel::Pontic>( alsoModifiedObj ) )
                            teethIds.insert( tooth->getToothID() );
                    }
                }
                else if ( event.type() == CompassEvent::Type::EndModify )
                {
                    DentalBitset teethIds;
                    teethIds.insert( pontic->getToothID() );

                    const auto& alsoModifiedObjects =
                        ( (const CompassEventEndModifyData*)event.data() )->alsoModifiedObjects;
                    for ( auto& alsoModifiedObj : alsoModifiedObjects )
                    {
                        if ( auto tooth = std::dynamic_pointer_cast<DataModel::Pontic>( alsoModifiedObj ) )
                            teethIds.insert( tooth->getToothID() );
                    }

                    if ( !teethIds.empty() )
                    {
                        MR::AppendHistory<SI::HistoryActions::PonticStagesChanged>( teethIds, false );
                        const int currentStageIndex = DataModel::getActiveStageIndex();
                        auto initialStageIndex = pontic->getStages().getInitialStageIndex();
                        auto finalStageIndex = pontic->getStages().getFinalStageIndex();
                        if ( currentStageIndex == initialStageIndex )
                        {
                            pontic->getStages().setInitialXf( pontic->xf() );
                        }
                        else if ( currentStageIndex >= finalStageIndex )
                        {
                            pontic->getStages().setFinalXf( pontic->xf() );
                            {
                                // SP:: Old cases (with pontics) support
                                // If we have some stages after the final, just remove them
                                MR::BitSet toRemoveStages;
                                for ( const auto& stage : pontic->getStages() )
                                    if ( stage.first > finalStageIndex )
                                        toRemoveStages.autoResizeSet( stage.first, true );
                                for ( auto index : toRemoveStages )
                                    pontic->getStages().removeKeyPoint( int( index ) );
                            }
                        }
                        else if ( currentStageIndex > initialStageIndex && currentStageIndex < finalStageIndex )
                        {
                            DataModel::StagingKeyPoint stagingKeyPoint = DataModel::StagingKeyPoint::withOrigin(
                                pontic->xf(), DataModel::StagingKeyPointOrigin::Doctor );
                            stagingKeyPoint.ponticKeyPointType = DataModel::PonticKeyPointType::Manual;
                            pontic->getStages().setKeyPoint( currentStageIndex, stagingKeyPoint );
                        }
                        EventDataTeethChanged eventData{ teethIds };
                        DataModel::signal()( { Event::Type::PonticsStagingChanged, &eventData } );
                    }
                }
            } );
    }
}

void PonticSetupPlugin::onStopPositioning_()
{
    if ( auto expCompass = ExperimentalCompassPlugin::instance() )
    {
        if ( !expCompass )
            return;

        compassConnection_.disconnect();
        expCompass->unregisterObject( registeredCompassObject_ );
        if ( !expCompass->isAvailable() )
            expCompass->enable( false );
    }
}

void PonticSetupPlugin::onObjectMoved_( DataModel::Tooth* )
{}

std::shared_ptr<DataModel::Pontic> PonticSetupPlugin::checkIfPickedObjectIsPontic_(
    const std::shared_ptr<MR::VisualObject>& obj )
{
    return std::dynamic_pointer_cast<DataModel::Pontic>( obj );
}

void PonticSetupPlugin::onActivatePontic_( bool sendSignal )
{
    if ( pontic_ )
    {
        auto [s, e] = pontic_->getPresenceStages();
        stageStart_ = s;
        stageEnd_ = e;
        updateComboLists_();
        if ( sendSignal )
        {
            DentalBitset teethIds;
            teethIds.set( pontic_->getToothID(), true );
            EventDataTeethChanged eventData{ teethIds };
            DataModel::signal()( { Event::Type::PonticsStagingChanged, &eventData } );
        }
    }
}

namespace
{

std::vector<std::string> toothLabels( const std::vector<ToothID>& ids )
{
    std::vector<std::string> labels;
    labels.reserve( ids.size() );
    for ( const ToothID id : ids )
        labels.push_back( toString( id ) );
    return labels;
}

std::vector<std::string> neighbourLabels( const std::vector<ToothID>& ids )
{
    std::vector<std::string> labels;
    labels.reserve( ids.size() );
    for ( const ToothID id : ids )
        labels.push_back(
            fmt::format( "{} {}", id.isPontic() ? s_tr( "Pontic" ) : s_tr( "Tooth" ), id.linkedLabel() ) );
    return labels;
}

bool drawCombo( const char* label, int* value, const std::vector<std::string>& options )
{
    if ( !value )
        return false;

    float scl = MR::UI::scale();
    ImGui::SetNextItemWidth( 100 * scl );
    if ( options.empty() || *value >= options.size() )
    {
        ImGui::BeginDisabled();
        *value = 0;
        SI::UI::combo( label, value, { "None" }, true, {}, "None" );
        ImGui::EndDisabled();
        return false;
    }
    return SI::UI::combo( label, value, options, true, {}, "None" );
}

std::string jawName( const JawType jawType )
{
    return jawType == JawType::Upper ? s_tr( "Upper jaw" ) : s_tr( "Lower jaw" );
}

std::string neighbourCellText( const ToothID neighbourId )
{
    return neighbourId.isValid() ? neighbourId.linkedLabel() : "-";
}

// Never taller than a text line, so that the button does not stretch the table row it is drawn in.
float deleteButtonSize()
{
    return std::min( 16.f * MR::UI::scale(), ImGui::GetTextLineHeight() );
}

} // namespace

void PonticSetupPlugin::drawPonticsTable_()
{
    std::vector<std::shared_ptr<DataModel::Pontic>> pontics;
    for ( const std::shared_ptr<DataModel::Pontic> pontic : DataModel::getPontics( DataModel::getActiveJawPair() ) )
        if ( pontic )
            pontics.push_back( pontic );

    constexpr ImGuiTableFlags cTableFlags =
        ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY;
    constexpr int cMaxVisibleRows = 5;

    HelpersUI::WithStyle tableStyle( SI::UI::cDialogTableStyle );
    const float rowHeight = ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2.f;
    const ImVec2 tableSize{ 0.f, rowHeight * float( 1 + std::min( int( pontics.size() ), cMaxVisibleRows ) ) };
    if ( pontics.empty() )
        SI::UI::hintText( s_tr( "No pontics in the case." ) );
    else if ( SI::UI::beginDialogTable( "##PonticsTable", 6, cTableFlags, tableSize, rowHeight ) )
    {
        ImGui::TableSetupScrollFreeze( 0, 1 );
        ImGui::TableSetupColumn( _tr( "Pontic ID" ), ImGuiTableColumnFlags_WidthFixed );
        ImGui::TableSetupColumn( _tr( "Jaw" ) );
        ImGui::TableSetupColumn( _tr( "Stages" ), ImGuiTableColumnFlags_WidthFixed );
        ImGui::TableSetupColumn( _tr( "Prev Neighbor" ) );
        ImGui::TableSetupColumn( _tr( "Next Neighbor" ) );
        // The icon button draws itself without submitting a size, so the column cannot auto-fit it.
        ImGui::TableSetupColumn( "##delete", ImGuiTableColumnFlags_WidthFixed, deleteButtonSize() );
        ImGui::TableHeadersRow();

        ImGui::PushStyleColor( ImGuiCol_Text, SI::UI::styleColor( SI::UI::cDialogTableStyle, "LabelColor" ) );
        const std::string deletionBlockReason = ponticDeletionBlockReason();
        for ( const auto& pontic : pontics )
            drawPonticRow_( pontic, deletionBlockReason );
        ImGui::PopStyleColor();

        SI::UI::endDialogTable();
    }
    scrollToSelectedRow_ = false;
}

void PonticSetupPlugin::drawPonticRow_(
    const std::shared_ptr<DataModel::Pontic>& pontic, const std::string& deletionBlockReason )
{
    const std::string toothLabel = pontic->getToothID().linkedLabel();
    ImGui::PushID( pontic.get() );
    // the test engine knows a button by its label, and every row names its delete button alike
    const MR::UI::TestEngine::TreeGuard rowGroup( toothLabel );
    ImGui::TableNextRow();
    ImGui::TableNextColumn();

    const bool isSelected = pontic == pontic_;
    if ( SI::UI::dialogTableRowSelectable( toothLabel.c_str(), isSelected ) && !isSelected )
        selectPontic_( pontic );
    if ( isSelected && scrollToSelectedRow_ )
        ImGui::SetScrollHereY( 0.5f );

    ImGui::TableNextColumn();
    ImGuiHelpers::tableCellText( jawName( pontic->getJawType() ) );

    ImGui::TableNextColumn();
    const auto [stageStart, stageEnd] = pontic->getPresenceStages();
    ImGuiHelpers::tableCellText( SI::UI::stageRangeToString( stageStart, stageEnd, pontic->getJawType() ) );

    ImGui::TableNextColumn();
    ImGuiHelpers::tableCellText( neighbourCellText( pontic->getPrevNeighborId() ) );

    ImGui::TableNextColumn();
    ImGuiHelpers::tableCellText( neighbourCellText( pontic->getNextNeighborId() ) );

    ImGui::TableNextColumn();
    const float buttonSize = deleteButtonSize();
    HelpersUI::WithStyle iconButtonStyle( "FlatIconButton" );
    if ( ImGuiHelpers::buttonIconicSvg(
             SI::UI::cDeleteContourIcon, { buttonSize, buttonSize }, "##DeletePontic", { buttonSize, buttonSize },
             _tr( "Delete the pontic." ), deletionBlockReason.c_str() ) )
        askToDeletePontic_( pontic );

    ImGui::PopID();
}

void PonticSetupPlugin::selectPontic_( const std::shared_ptr<DataModel::Pontic>& pontic )
{
    Visibility::showToothWithParents(
        DataModel::getActiveJawPair(), *pontic, DataModel::getActiveStageIndex(), Visibility::managedViewports() );

    pontic_ = pontic;
    onActivatePontic_( false );

    ponticAwaitingCompass_ = pontic;
    if ( const auto compassPlugin = ExperimentalCompassPlugin::instance();
         compassPlugin && !compassPlugin->isEnabled() )
        PluginsManager::activatePlugin( compassPlugin );
    pickPonticAwaitingCompass_();
}

void PonticSetupPlugin::pickPonticAwaitingCompass_()
{
    const auto pontic = ponticAwaitingCompass_.lock();
    const auto compassPlugin = ExperimentalCompassPlugin::instance();
    if ( pontic && pontic == pontic_ && compassPlugin && compassPlugin->isEnabled() )
    {
        // The compass refuses the pontic while positioning is blocked; the row stays selected all the same
        compassPlugin->pickObject( pontic );
        ponticAwaitingCompass_.reset();
    }
}

void PonticSetupPlugin::drawDialogContent_( ImGuiContext* )
{
    pickPonticAwaitingCompass_();

    const ImVec2 buttonSize( style_->dialogWidth() / 3, 0.f );

    const std::string blockReason = ponticPositioningBlockReason();
    if ( !blockReason.empty() )
        ImGui::TextColored( convertToIm( MR::Color::red() ), "%s", blockReason.c_str() );

    if ( !blockReason.empty() )
        ImGui::BeginDisabled();

    SI::UI::separatorWithInfo(
        _tr( "Adds a pontic from the teeth library in place of a missing tooth.\n"
             "Assign ID - the number of the tooth the pontic stands for.\n"
             "Lib ID - the library tooth whose shape the pontic takes; it follows Assign ID when the library has "
             "that tooth.\n"
             "Replace the tooth - the tooth of that number is extracted from the current stage, or from the start "
             "in Final Position.\n"
             "The new pontic is set between the nearest teeth of its jaw and linked to them as its neighbors." ),
        _tr( "New pontic" ) );
    if ( HelpersUI::drawLibrarySelector( usedLibraryIndex_, availableLibrariesForCurrentCase_ ) )
    {
        Logs::info( "Library Selected: {}", availableLibrariesForCurrentCase_[usedLibraryIndex_].name );
    }
    if ( drawCombo( _tr( "Assign ID" ), &toothAssignIdx_, toothLabels( assignableToothIds_ ) ) )
    {
        const auto sameToothInLibrary =
            std::find( libraryToothIds_.begin(), libraryToothIds_.end(), assignableToothIds_[toothAssignIdx_] );
        if ( sameToothInLibrary != libraryToothIds_.end() )
            toothIdx_ = int( sameToothInLibrary - libraryToothIds_.begin() );
    }
    ImGui::SameLine();
    drawCombo( _tr( "Lib ID" ), &toothIdx_, toothLabels( libraryToothIds_ ) );
    if ( ImGui::Button( _tr( "Add pontic" ), buttonSize ) )
        load_();

    SI::UI::checkbox( _tr( "Replace the tooth" ), &replaceTheTooth_ );

    if ( !blockReason.empty() )
        ImGui::EndDisabled();

    // Deleting is not positioning: the list stays usable on any stage
    SI::UI::separatorWithInfo(
        _tr( "The pontics of the case.\n"
             "Click a row to edit its pontic below: its jaw is shown in the scene, and the pontic too if it is present "
             "on the stage; the compass picks it. Clicking a pontic in the scene selects its row.\n"
             "The cross deletes the pontic with all its settings; Undo brings it back." ),
        _tr( "Pontics" ) );
    drawPonticsTable_();

    if ( !blockReason.empty() )
        ImGui::BeginDisabled();

    ImGui::BeginDisabled( !pontic_ );
    if ( pontic_ )
    {
        const std::string editHeader = fmt::format( f_tr( "Edit pontic: {}" ), pontic_->getToothID().linkedLabel() );
        SI::UI::separatorWithInfo(
            _tr( "Start stage, End stage - the stages the pontic is present on.\n\n"
                 "Prev Neighbor, Next Neighbor - the teeth the pontic is linked to, one on each side. A linked "
                 "pontic follows its neighbors on every stage:\n"
                 "- with two neighbors it is scaled to fill the gap between them and touches both;\n"
                 "- with one neighbor it moves with that tooth and keeps touching it, without scaling.\n"
                 "When the staging of a neighbor changes, the stages of the pontic are calculated anew, and its "
                 "corrections made with the compass are lost. The pontic reaches its final position on the latest "
                 "final stage of its neighbors.\n"
                 "A pontic without neighbors does not follow the teeth and stays where it was put.\n"
                 "Only a tooth present on all stages of the pontic can be its neighbor: a neighbor extracted on "
                 "one of them is unlinked." ),
            editHeader.c_str() );

        if ( drawCombo( _tr( "Start stage" ), &stageStartUIIdx_, startStageComboList_ ) )
        {
            stageStart_ = atoi( startStageComboList_[stageStartUIIdx_].c_str() );
            verifyNeighboursOnPresenceChanged_();
        }
        ImGui::SameLine();
        if ( drawCombo( _tr( "End stage" ), &stageEndUIIdx_, stopStageComboList_ ) )
        {
            stageEnd_ = atoi( stopStageComboList_[stageEndUIIdx_].c_str() );
            verifyNeighboursOnPresenceChanged_();
        }

        const bool hasLeftNeighbourCandidates = !leftNeiToothIDList_.empty();
        ImGui::BeginDisabled( !hasLeftNeighbourCandidates );
        auto prevNeiOn = pontic_ ? pontic_->getPrevNeighborId().isValid() : false;
        if ( SI::UI::checkbox( _tr( "Prev Neighbor On" ), &prevNeiOn ) )
        {
            if ( prevNeiOn )
            {
                findBestPrevCandidateAndUpdate_();
            }
            else
            {
                pontic_->setPrevNeighborId( {} );
                updatePonticPositioning_();
            }
        }
        ImGui::BeginDisabled( !prevNeiOn );
        ImGui::SameLine();
        if ( drawCombo( _tr( "Prev Neighbor" ), &leftNeighborIdUIIdx_, neighbourLabels( leftNeiToothIDList_ ) ) )
        {
            ToothID leftNeighborId = leftNeiToothIDList_[leftNeighborIdUIIdx_];
            pontic_->setPrevNeighborId( leftNeighborId );
            updatePonticPositioning_();
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();

        const bool hasRightNeighbourCandidates = !rightNeiToothIDList_.empty();
        ImGui::BeginDisabled( !hasRightNeighbourCandidates );
        auto nextNeiOn = pontic_ ? pontic_->getNextNeighborId().isValid() : false;
        if ( SI::UI::checkbox( _tr( "Next Neighbor On" ), &nextNeiOn ) )
        {
            if ( nextNeiOn )
            {
                findBestNextCandidateAndUpdate_();
            }
            else
            {
                pontic_->setNextNeighborId( {} );
                updatePonticPositioning_();
            }
        }
        ImGui::BeginDisabled( !nextNeiOn );
        ImGui::SameLine();
        if ( drawCombo( _tr( "Next Neighbor" ), &rightNeighborIdUIIdx_, neighbourLabels( rightNeiToothIDList_ ) ) )
        {
            ToothID rightNeighborId = rightNeiToothIDList_[rightNeighborIdUIIdx_];
            pontic_->setNextNeighborId( rightNeighborId );
            updatePonticPositioning_();
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
    }
    ImGui::EndDisabled();

    if ( !blockReason.empty() )
        ImGui::EndDisabled();
}

void PonticSetupPlugin::findBestPrevCandidateAndUpdate_()
{
    if ( pontic_ )
    {
        if ( pontic_->getPrevNeighborId().isValid() )
        {
            Logs::warn( "Pontic already has a valid previous neighbor. No need for proposal" );
            // SP::TODO (?) return
        }

        auto neighbours = PonticHelpful::getNeighbourCandidates( pontic_ );
        auto prevRecomended = neighbours.recomended.first;
        if ( prevRecomended.isValid() )
        {
            pontic_->setPrevNeighborId( prevRecomended );
            PonticPositioner::positionAndStaging( pontic_ );

            DentalBitset teethIds;
            teethIds.set( pontic_->getToothID(), true );
            EventDataTeethChanged eventData{ teethIds };
            DataModel::signal()( { Event::Type::PonticsStagingChanged, &eventData } );
            updateComboLists_();
        }
    }
}

void PonticSetupPlugin::findBestNextCandidateAndUpdate_()
{
    if ( pontic_ )
    {
        if ( pontic_->getNextNeighborId().isValid() )
        {
            Logs::warn( "Pontic already has a valid previous neighbor. No need for proposal" );
            // SP::TODO (?) return
        }

        auto neighbours = PonticHelpful::getNeighbourCandidates( pontic_ );
        auto nextRecomended = neighbours.recomended.second;
        if ( nextRecomended.isValid() )
        {
            pontic_->setNextNeighborId( nextRecomended );
            PonticPositioner::positionAndStaging( pontic_ );

            DentalBitset teethIds;
            teethIds.set( pontic_->getToothID(), true );
            EventDataTeethChanged eventData{ teethIds };
            DataModel::signal()( { Event::Type::PonticsStagingChanged, &eventData } );
            updateComboLists_();
        }
    }
}

void PonticSetupPlugin::updatePonticPositioning_()
{
    std::shared_ptr<DataModel::Tooth> prevNeighbor;
    std::shared_ptr<DataModel::Tooth> nextNeighbor;
    if ( auto opt = pontic_->getPrevNeighborId(); opt.isValid() )
        prevNeighbor = DataModel::getTooth( DataModel::getActiveJawPair(), opt );
    if ( auto opt = pontic_->getNextNeighborId(); opt.isValid() )
        nextNeighbor = DataModel::getTooth( DataModel::getActiveJawPair(), opt );
    PonticPositioner::positionAndStaging( pontic_, nextNeighbor, prevNeighbor );

    DentalBitset teethIds;
    teethIds.set( pontic_->getToothID(), true );
    EventDataTeethChanged eventData{ teethIds };
    DataModel::signal()( { Event::Type::PonticsStagingChanged, &eventData } );
}

void PonticSetupPlugin::verifyNeighboursOnPresenceChanged_()
{
    if ( pontic_ )
    {
        // SP::TODO add history about pontic lifetime change
        pontic_->setPresenceStages( stageStart_, stageEnd_ );
        PonticHelpful::checkStagesVerifyNeighboursAndUpdateStaging( pontic_ );
        int stageIdx = DataModel::StageController::instance().getActive().index;
        auto presentedPontics = DataModel::getTeethIdsPresented(
            DataModel::getActiveJawPair(), stageIdx, pontic_->getJawType(), DataModel::ExactToothType::Pontic );
        pontic_->setVisible( presentedPontics[pontic_->getToothID()] );
        updateComboLists_();
    }
}

void PonticSetupPlugin::updateComboLists_()
{
    const auto jawPair = DataModel::getActiveJawPair();

    libraryToothIds_.clear();
    assignableToothIds_.clear();

    DentalBitset ids = DentalBitset::Presets::allTeeth();

    for ( auto i : ids )
    {
        if ( i.number() == 8 )
        {
            continue;
        }
        libraryToothIds_.push_back( i );

        const ToothID ponticId = ToothID::fromToothIndexAndBitIndex( i.toothIndex(), 1 );
        if ( DataModel::hasTeeth( jawPair, i.jawType() ) && !DataModel::getTooth( jawPair, ponticId ) )
            assignableToothIds_.push_back( i );
    }
    toothIdx_ = std::clamp( toothIdx_, 0, std::max( int( libraryToothIds_.size() ) - 1, 0 ) );
    toothAssignIdx_ = std::clamp( toothAssignIdx_, 0, std::max( int( assignableToothIds_.size() ) - 1, 0 ) );
    if ( pontic_ )
    {
        auto stageCount = DataModel::StageController::instance().count( pontic_->getJawType() );
        startStageComboList_.clear();
        stopStageComboList_.clear();
        auto [stageStart, stageEnd] = pontic_->getPresenceStages();
        stageStart = std::clamp( stageStart, 0, stageCount - 1 );
        stageEnd = std::clamp( stageEnd, 0, stageCount - 1 );

        stageStart_ = stageStart;
        stageEnd_ = stageEnd;

        stageStartUIIdx_ = -1;
        stageEndUIIdx_ = -1;
        if ( stageCount <= 2 )
        {
            stageStart_ = 0;
            stageEnd_ = 1;
        }
        else
        {
            for ( int i = 0; i < stageCount; i++ )
            {
                if ( i < stageEnd_ )
                {
                    startStageComboList_.push_back( std::to_string( i ) );
                    if ( i == stageStart_ )
                    {
                        stageStartUIIdx_ = int( startStageComboList_.size() - 1 );
                    }
                }
                if ( i > stageStart_ )
                {
                    stopStageComboList_.push_back( std::to_string( i ) );
                    if ( i == stageEnd_ )
                    {
                        stageEndUIIdx_ = int( stopStageComboList_.size() - 1 );
                    }
                }
            }
        }
        leftNeiToothIDList_.clear();
        rightNeiToothIDList_.clear();

        auto neighbours = PonticHelpful::getNeighbourCandidates( pontic_ );
        auto [leftBitset, rightBitSet] = neighbours.candidates;

        // SP::TODO delete this lambda
        [[maybe_unused]] auto printDebugInfo = [&]()
        {
            std::string s = "leftBitset: ";
            for ( auto i : leftBitset )
            {
                s += std::to_string( i.fdi() ) + " ";
            }
            Logs::info( "{}", s );
            if ( auto opt = pontic_->getPrevNeighborId(); opt.isValid() )
            {
                Logs::error( "Prev = {}", opt.fdi() );
            }

            std::string ss = "rightBitSet: ";
            for ( auto i : rightBitSet )
            {
                ss += std::to_string( i.fdi() ) + " ";
            }
            Logs::info( "{}", ss );
            if ( auto opt = pontic_->getNextNeighborId(); opt.isValid() )
            {
                Logs::error( "Next = {}", opt.fdi() );
            }
        };
        for ( auto i : leftBitset )
        {
            leftNeiToothIDList_.push_back( i );
            if ( auto opt = pontic_->getPrevNeighborId(); opt.isValid() )
            {
                if ( i == opt )
                {
                    leftNeighborIdUIIdx_ = int( leftNeiToothIDList_.size() ) - 1;
                }
            }
        }
        for ( auto i : rightBitSet )
        {
            rightNeiToothIDList_.push_back( i );
            if ( auto opt = pontic_->getNextNeighborId(); opt.isValid() )
            {
                if ( i == opt )
                {
                    rightNeighborIdUIIdx_ = int( rightNeiToothIDList_.size() ) - 1;
                }
            }
        }
    }
}

MR_REGISTER_RIBBON_ITEM( PonticSetupPlugin );
