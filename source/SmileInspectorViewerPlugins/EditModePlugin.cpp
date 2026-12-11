#include "EditModePlugin.h"

#include "EmbeddedViewerBridge.h"

#include "SmileInspectorCommonPlugins/AnimationPlugin.h"
#include "SmileInspectorCommonPlugins/AppStatePlugin.h"
#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"
#include "SmileInspectorCommonPlugins/ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "SmileInspectorCommonPlugins/HistoryActions.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/StagePlayerPlugin.h"
#include "SmileInspectorCommonPlugins/ToothAxes.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/RevisionsUtils.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/Pontic.h"
#include "DataModel/TeethTransforms.h"

#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{

EditModePlugin* sInstance{ nullptr };

constexpr const char* SETUP_NOT_SAVED = _t( "Setup was not saved" );
constexpr const char* SETUP_NOT_SAVED_TO_SERVER_FMT = _t( "Setup \"{}\" was not saved to the server: {}" );
constexpr const char* RETRY_OR_STAY =
    _t( "Retry the save, or stay in Edit: the changes are kept, and leaving Edit saves them again." );
constexpr const char* RETRY = _t( "Retry" );
constexpr const char* STAY_IN_EDIT = _t( "Stay in Edit" );

} // namespace

EditModePlugin::EditModePlugin() : SmileBasePlugin( "Edit" )
{
    sInstance = this;
}

EditModePlugin::~EditModePlugin()
{
    sInstance = {};
}

EditModePlugin* EditModePlugin::instance()
{
    return sInstance;
}

std::string EditModePlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();

    return {};
}

bool EditModePlugin::onSmilePluginEnable_()
{
    const auto jawPair = DataModel::getActiveJawPair();
    if ( !DataModel::isRevisionCanBeUnlocked( jawPair ) )
        return false;

    DataModel::lockRevision( jawPair, false );
    Logs::info( "Revision {} have been unlocked", jawPair->getRevisionName() );

    // the offset table from initial to final, the bite kept, the tooth guides go with the mode: AppStatePlugin
    AppState::setWorkflowMode( AppState::WorkflowMode::FinalPosition );

    auto& stageController = DataModel::StageController::instance();
    if ( !stageController.isFinalActive() )
        (void)stageController.switchTo( stageController.getFinal() );

    // the offset table comes with the mode, by technical.WorkflowModes.FinalPosition of the viewer's config

    // enable animation mode in staging player
    if ( const auto stagePlayerPlugin = StagePlayerPlugin::instance() )
        stagePlayerPlugin->enableAnimatingMode( true );

    // IPR Values, if open, reopens for editing on its own, told of the unlock above
    setupMRS_();
    EmbeddedViewerBridge::notifyEditModeEntered();

    return true;
}

bool EditModePlugin::onSmilePluginDisable_()
{
    AppState::resetWorkflowMode();

    resetMRS_();

    const auto jawPair = DataModel::getActiveJawPair();
    if ( jawPair )
    {
        DataModel::lockRevision( jawPair, true );
        Logs::info( "Revision {} have been locked", jawPair->getRevisionName() );
        // Closed past saveThenClose - the application ending: the changes go up as leaving Edit always sent them, and
        // a failure is only logged, nobody being left to ask
        if ( !closingSaved_ && MR::HistoryStore::getViewerInstance()->getStackPointer() > 0 )
        {
            Logs::info( "Exporting revision {} to CMS...", jawPair->getRevisionName() );
            CaseManagement::exportRevisionWithProgress(
                jawPair->getUid(), [jawPair]() { EmbeddedViewerBridge::notifyRevisionSaved( jawPair ); },
                [name = jawPair->getRevisionName()]( const std::string& )
                { Logs::error( "Revision {} was not saved as Edit closed", name ); } );
        }
    }

    // disable animation mode in staging player
    if ( const auto stagePlayerPlugin = StagePlayerPlugin::instance() )
        stagePlayerPlugin->enableAnimatingMode( false );

    // Told of the lock, Attachments close and IPR Values reopens read-only; IPR Values and its labels close
    // with the mode instead, as the viewer's technical.WorkflowModes.FinalPosition.offOnLeave names it
    historyMoveTooth_.reset();
    EmbeddedViewerBridge::notifyEditModeExited();

    return true;
}

bool EditModePlugin::action()
{
    // leaving Edit by its button saves first, and stays if that fails
    if ( isEnabled() )
    {
        saveThenClose( {} );
        // closed at once when there was nothing to save; still open while its changes are being saved
        return !isEnabled();
    }
    return SmileBasePlugin::action();
}

void EditModePlugin::saveThenClose( std::function<void()> onClosed )
{
    if ( !isEnabled() )
    {
        if ( onClosed )
            onClosed();
        return;
    }
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair || MR::HistoryStore::getViewerInstance()->getStackPointer() == 0 )
    {
        close_( std::move( onClosed ) );
        return;
    }

    // the file of the revision says whether it is locked: locked before it is written, as leaving Edit always did
    DataModel::lockRevision( jawPair, true );
    Logs::info( "Exporting revision {} to CMS...", jawPair->getRevisionName() );
    const auto uid = jawPair->getUid();
    CaseManagement::exportRevisionWithProgress(
        uid,
        [this, uid, onClosed]()
        {
            if ( const auto& saved = DataModel::getJawPairByUid( uid ) )
                EmbeddedViewerBridge::notifyRevisionSaved( saved );
            close_( onClosed );
        },
        [this, uid, onClosed]( const std::string& error )
        {
            // still in Edit: the revision open for its changes again
            if ( const auto& notSaved = DataModel::getJawPairByUid( uid ) )
                DataModel::lockRevision( notSaved, false );
            // Cancel is the user's own choice, told by the progress and not by the text of the error: Edit stays, no
            // dialog, and what was to follow the close does not happen
            if ( MR::ProgressBar::isCanceled() )
            {
                Logs::info( "Saving revision {} canceled: Edit stays open with its changes", uid );
                return;
            }
            askRetryOrStay_( uid, onClosed, error );
        } );
}

void EditModePlugin::close_( const std::function<void()>& onClosed )
{
    closingSaved_ = true;
    const bool closed = enable( false );
    closingSaved_ = false;
    if ( closed && onClosed )
        onClosed();
}

void EditModePlugin::askRetryOrStay_(
    const std::string& revisionUid, std::function<void()> onClosed, const std::string& error )
{
    const auto& jawPair = DataModel::getJawPairByUid( revisionUid );
    const auto name = jawPair ? jawPair->getRevisionName() : revisionUid;
    Logs::warn( "Revision {} was not saved, the user is asked to retry or to stay in Edit", name );
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::YesNo,
          .name = s_tr( SETUP_NOT_SAVED ),
          .texts = { fmt::format( f_tr( SETUP_NOT_SAVED_TO_SERVER_FMT ), name, error ), s_tr( RETRY_OR_STAY ) },
          .okYesCallback = [this, onClosed]() { saveThenClose( onClosed ); },
          // what was to follow the close - a switch of setups - does not happen: the edit stays where it is
          .noCallback = []() { Logs::info( "Edit stays open with its changes" ); },
          .yesButtonName = s_tr( RETRY ),
          .noButtonName = s_tr( STAY_IN_EDIT ),
          .closeByEsc = false } );
}

void EditModePlugin::setupMRS_()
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
                return DataModel::isToothMovableInFinePos( DataModel::getActiveJawPair(), tooth->getToothID() ) ||
                    // SP::TODO resolve it on ToothChart status level instead of isPontic
                    tooth->getToothID().isPontic();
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

            if ( toothObj->getToothID().isPontic() )
            {
                if ( event.type() == CompassEvent::Type::StartModify )
                {
                    DentalBitset changedBs;
                    changedBs.set( toothObj->getToothID(), true );
                    historyMoveTooth_ = std::make_shared<SI::HistoryActions::PonticStagesChanged>( changedBs, false );
                }
                // SP::TODO Probably we need to maintain symmetrical tooth/pontic modification
                // This might require CompassEvent::Type::ProcessModify processing, i.e. alsoModifiedObjects
                else if ( event.type() == CompassEvent::Type::EndModify )
                {
                    auto dmXf = toothObj->getStages().getFinalXf();
                    if ( toothObj->xf() != dmXf )
                    {
                        toothObj->getStages().setFinalXf( toothObj->xf() );
                        MR::AppendHistory( historyMoveTooth_ );
                    }
                    historyMoveTooth_.reset();
                }
            }
            else
            {
                if ( event.type() == CompassEvent::Type::StartModify )
                {
                    const auto& jawPair = DataModel::getActiveJawPair();
                    historyMoveTooth_ = std::make_shared<SI::HistoryActions::TeethFinalXfChanged>(
                        DataModel::getTeethIdsMovableInFinePos( jawPair, toothObj->getToothID().jawType() ) );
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
                        MR::AppendHistory( historyMoveTooth_ );
                        historyMoveTooth_.reset();
                    }
                }
            }
        } );
    PluginsManager::activatePlugin( compassPlugin_ );
}

void EditModePlugin::resetMRS_()
{
    if ( !compassPlugin_ )
        return;

    compassConnection_.disconnect();
    compassPlugin_->unregisterObject( registeredCompassObject_ );
    compassPlugin_->enable( false );
}

bool EditModePlugin::isFinalPosModifiable_() const
{
    if ( !DataModel::StageController::instance().isFinalActive() )
        return false; // final stage is not active

    if ( AnimationPlugin::instance()->isAnimatingActive() )
        return false; // animation is active

    return true;
}

MR_REGISTER_RIBBON_ITEM( EditModePlugin )
