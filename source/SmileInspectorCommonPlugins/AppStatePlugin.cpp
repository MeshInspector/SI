#include "AppStatePlugin.h"

#include "AttachmentProblemsHighlight.h"
#include "BottomPanelController.h"
#include "ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "GingivaDeformPlugins.h"
#include "IPLabelsPlugin.h"
#include "LastActivityTime.h"
#include "MechanicalArticulator/VirtualBiteController.h"
#include "OcclusogramTeethPlugin.h"
#include "PluginsManager.h"
#include "StagePlayerPlugin.h"
#include "TeethColorizerPlugin.h"
#include "TeethContactsTacker.h"
#include "TeethMovementTableWidget.h"
#include "ToothGuidesPlugin.h"
#include "UpdateRibbonMenu.h"

#include "SmileInspectorBasicUtils/AnimationWidget.h"
#include "SmileInspectorBasicUtils/AppUtils.h"
#include "SmileInspectorBasicUtils/AttachmentsProblemsColoring.h"
#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/ColorGingiva.h"
#include "SmileInspectorBasicUtils/ColorTeeth.h"
#include "SmileInspectorBasicUtils/DefaultAppearance.h"
#include "SmileInspectorBasicUtils/DentalMaterials.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/AttachmentsCorrectness.h"
#include "DataModelUtils/CommentsService.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/TaskManager.h"
#include "DataModelUtils/TeethXf.h"
#include "DataModelUtils/WebServices/LCSCommunication.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "DataModel/Attachment.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/FakeGingiva.h"
#include "DataModel/Pontic.h"
#include "DataModel/SkullBone.h"
#include "DataModel/Stage.h"

#include "Utils/FatalErrors.h"

#include "MRCommonPlugins/ViewerButtons/MRSceneControlMenuItems.h"

#include "MRMesh/MRObjectsAccess.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRLocale.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRSceneCache.h"
#include "MRViewer/MRStatePlugin.h"

#include <chrono>

namespace
{

bool sAttachmentProblemsFollowed()
{
    return AttachmentsProblemsColoring::isEnabled() || AttachmentProblemsHighlight::instance().followedByScene();
}

AppStatePlugin* sInstance{ nullptr };

bool sGingivaDeformCommandPending = false;
bool sGingivaDeformRestartWanted = false;

void sSwitchGingivaDeformPlugins()
{
    if ( sGingivaDeformRestartWanted )
        GingivaDeformPlugins::enable( false );
    GingivaDeformPlugins::enable( true );
    sGingivaDeformCommandPending = false;
    sGingivaDeformRestartWanted = false;
}

// once after the command: a build of two jaws, or its undo, changes the case several times
void sSwitchGingivaDeformPluginsAfterCommand( const bool restart )
{
    sGingivaDeformRestartWanted = sGingivaDeformRestartWanted || restart;
    if ( sGingivaDeformCommandPending )
        return;
    sGingivaDeformCommandPending = true;
    MR::CommandLoop::appendCommand( sSwitchGingivaDeformPlugins );
}

AppState::WorkflowMode _workflowMode = AppState::WorkflowMode::Default;

void sSetupVisibilityOnCaseOpened()
{
    // every pair is set up, only the active one shows
    for ( int index = 0; index < DataModel::getJawPairCount(); ++index )
    {
        const auto jawPair = DataModel::getJawPair( index );
        jawPair->setVisible( false );
        // the initial stage is active when a case opens; the doctor viewer moves to the final one after this
        Visibility::setupOnCaseOpened( jawPair, DataModel::getActiveStageIndex() );

        for ( const auto jawType : { JawType::Upper, JawType::Lower } )
        {
            if ( const auto bone = DataModel::getSkullBone( jawPair, jawType ) )
            {
                MR::ViewportProperty<uint8_t> alphaProperty( static_cast<uint8_t>( 128 ) );
                bone->setGlobalAlphaForAllViewports( alphaProperty );
            }
        }
    }
    DataModel::getActiveJawPair()->setVisible( true );
}

void sActivatePluginsOnCaseOpen()
{
    const auto& names = MLHelpers::getConfig<std::vector<std::string>, "technical.PluginsActiveOnCaseOpen">();
    const auto& items = MR::RibbonSchemaHolder::schema().items;

    for ( const auto& name : names )
    {
        const auto it = items.find( name );
        if ( it == items.end() )
        {
            Logs::warn( "PluginsActiveOnCaseOpen: item \"{}\" is not registered", name );
            continue;
        }

        const auto plugin = it->second.item.get();
        if ( !plugin || plugin->isActive() )
            continue;

        // a single attempt: an item unavailable for the opened case stays off
        if ( !PluginsManager::activatePlugin( plugin ) )
            Logs::info( "PluginsActiveOnCaseOpen: \"{}\" is not activated", name );
    }
}

// The offset table is on no ribbon tab: the bottom panel holds its space, so it is switched through the panel
bool sIsMovementTable( const std::string& name )
{
    const auto table = TeethMovementTableWidget::instance();
    return table && name == table->name();
}

// Turns the named tools on or off - items of the ribbon, as PluginsActiveOnCaseOpen names them
void sSwitchTools( const std::vector<std::string>& names, const bool on, const char* configKey )
{
    const auto& items = MR::RibbonSchemaHolder::schema().items;
    for ( const auto& name : names )
    {
        if ( sIsMovementTable( name ) )
        {
            if ( const auto bottomPanel = BottomPanelController::instance() )
                bottomPanel->setState(
                    on ? BottomPanelController::UiState::TeethMovement : BottomPanelController::UiState::None );
            continue;
        }

        const auto it = items.find( name );
        if ( it == items.end() || !it->second.item )
        {
            Logs::warn( "{}: item \"{}\" is not registered", configKey, name );
            continue;
        }
        const auto& item = it->second.item;
        if ( on )
        {
            if ( !item->isActive() && !PluginsManager::activatePlugin( item.get() ) )
                Logs::info( "{}: \"{}\" is not activated", configKey, name );
        }
        else if (
            const auto plugin = std::dynamic_pointer_cast<MR::StateBasePlugin>( item ); plugin && plugin->isEnabled() )
        {
            plugin->enable( false );
        }
    }
}

// What a teeth-editing mode does to the tools, as technical.WorkflowModes says it
struct WorkflowModeTools
{
    const char* configName = ""; // for the log
    std::vector<std::string> onEnter; // turned on as the mode is entered
    std::vector<std::string> offOnLeave; // turned off as it is left, whoever turned them on
    // which contacts the labels show while it lasts; none, the user's settings
    std::optional<IPContacts::ShownContacts> ipContactsShown;
};

WorkflowModeTools sWorkflowModeTools( const AppState::WorkflowMode mode )
{
    switch ( mode )
    {
    case AppState::WorkflowMode::Default:
        return {};
    case AppState::WorkflowMode::FinalPosition:
        return {
            "WorkflowModes.FinalPosition",
            MLHelpers::getConfig<std::vector<std::string>, "technical.WorkflowModes.FinalPosition.onEnter">(),
            MLHelpers::getConfig<std::vector<std::string>, "technical.WorkflowModes.FinalPosition.offOnLeave">(),
            std::nullopt }; // the labels show what the user chose in Settings
    case AppState::WorkflowMode::Staging:
        return {
            "WorkflowModes.Staging",
            MLHelpers::getConfig<std::vector<std::string>, "technical.WorkflowModes.Staging.onEnter">(),
            MLHelpers::getConfig<std::vector<std::string>, "technical.WorkflowModes.Staging.offOnLeave">(),
            MLHelpers::getConfig<
                std::optional<IPContacts::ShownContacts>, "technical.WorkflowModes.Staging.ipContactsShown">() };
    }
    MLHelpers::fatalError( "Unknown workflow mode" );
}

// The coloring of the editing modes answers to the Active Jaw button and needs no switcher of its own. The doctor
// viewer has no such button and keeps it in its edit mode
bool sHidesColoringJawSwitcher( const AppState::WorkflowMode mode )
{
    return mode != AppState::WorkflowMode::Default && !Application::isDoctorViewer();
}

// What a mode needs before the plugin that entered it goes on: set at once, inside its enabling
void sEnterWorkflowModeAtOnce( const AppState::WorkflowMode mode )
{
    if ( mode == AppState::WorkflowMode::FinalPosition )
    {
        // the bite is kept while the final position is edited, not recomputed on each move
        VirtualBiteController::instance().toggleResetOnStagingChange( false );
        if ( const auto table = TeethMovementTableWidget::instance() )
            table->setMode( TeethTransforms::ToothTransformDeltaMode::InitialToFinal );
    }
    if ( const auto colorizer = TeethColorizerPlugin::instance(); colorizer && sHidesColoringJawSwitcher( mode ) )
        colorizer->setJawSwitcherNeeded( false );
}

// And what is set once the plugin is done: the tools draw from the final stage it moves to
void sEnterWorkflowMode( const AppState::WorkflowMode mode )
{
    // the guides are asked for, and kept true as the teeth move, whether the coloring reads them or not
    if ( const auto guides = ToothGuidesPlugin::instance(); guides && mode == AppState::WorkflowMode::FinalPosition )
        guides->calculateToothGuides();

    const auto tools = sWorkflowModeTools( mode );
    sSwitchTools( tools.onEnter, true, tools.configName );
    if ( const auto labels = IPLabelsPlugin::instance(); labels && tools.ipContactsShown )
        labels->setShownOverride( tools.ipContactsShown );
}

void sLeaveWorkflowMode( const AppState::WorkflowMode mode )
{
    const auto tools = sWorkflowModeTools( mode );
    sSwitchTools( tools.offOnLeave, false, tools.configName );
    if ( const auto labels = IPLabelsPlugin::instance(); labels && tools.ipContactsShown )
        labels->setShownOverride( std::nullopt );

    if ( const auto colorizer = TeethColorizerPlugin::instance(); colorizer && sHidesColoringJawSwitcher( mode ) )
        colorizer->setJawSwitcherNeeded( true );
    if ( mode == AppState::WorkflowMode::FinalPosition )
        VirtualBiteController::instance().toggleResetOnStagingChange( true );
}

// the mode the tools were last set for, so that leaving it undoes what entering it did
AppState::WorkflowMode sToolsMode = AppState::WorkflowMode::Default;

void sSetupVisibilityOnStageChanged( const std::shared_ptr<DataModel::JawPair>& jawPair, const int activeStageIndex )
{
    const auto stageMap = DataModel::getStageMap( jawPair );
    for ( auto& stage : stageMap )
    {
        stage.second->setVisible( stage.first.stageIndex == activeStageIndex );
    }
    // SP::TODO add pontics visibility update
}

void sSetupEMRS()
{
    if ( const auto pluginEMRS = ExperimentalCompassPlugin::instance() )
    {
        pluginEMRS->setCustomGetHotKeyStepCallback(
            []( const bool plus, const std::shared_ptr<MR::Object>& obj, const SM::ControlBit typeCompass,
                const ExperimentalCompassPlugin::ScreenMovementType typeScreenMovement,
                const ExperimentalCompassPlugin::Speed speed )
            {
                // Shouldn`t these callbacks be part of ExperimentalCompassPlugin?
                auto getMoveStepLambda = [&]( const ExperimentalCompassPlugin::Speed speed ) -> float
                {
                    const float smallMoveStep =
                        MLHelpers::getConfig<float, "technical.ExperimentalCompass.smallMoveStep">();
                    const float regularMoveStep =
                        MLHelpers::getConfig<float, "technical.ExperimentalCompass.regularMoveStep">();
                    const float largeMoveStep =
                        MLHelpers::getConfig<float, "technical.ExperimentalCompass.largeMoveStep">();

                    switch ( speed )
                    {
                    case ExperimentalCompassPlugin::Speed::fast:
                        return largeMoveStep;
                    case ExperimentalCompassPlugin::Speed::slow:
                        return smallMoveStep;
                    case ExperimentalCompassPlugin::Speed::regular:
                        return regularMoveStep;
                    default:
                        assert( false );
                        return 0.f;
                    }
                };

                auto getRotStepLambda = [&]( const ExperimentalCompassPlugin::Speed speed ) -> float
                {
                    const float smallRotStep =
                        degToRad( MLHelpers::getConfig<float, "technical.ExperimentalCompass.smallRotationStep">() );
                    const float regularRotStep =
                        degToRad( MLHelpers::getConfig<float, "technical.ExperimentalCompass.regularRotationStep">() );
                    const float largeRotStep =
                        degToRad( MLHelpers::getConfig<float, "technical.ExperimentalCompass.largeRotationStep">() );

                    switch ( speed )
                    {
                    case ExperimentalCompassPlugin::Speed::fast:
                        return largeRotStep;
                    case ExperimentalCompassPlugin::Speed::slow:
                        return smallRotStep;
                    case ExperimentalCompassPlugin::Speed::regular:
                        return regularRotStep;
                    default:
                        assert( false );
                        return 0.f;
                    }
                };

                float step = 0.f;
                int sign = 1;
                const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( obj );
                if ( tooth && typeCompass != SM::ControlBit::None )
                {
                    // move tooth by compass
                    const JawQuadrant quadrant = tooth->getToothID().quadrant();
                    XfUtils::TransformType transformType;
                    switch ( typeCompass )
                    {
                    case SM::ControlBit::RotX:
                        transformType = XfUtils::TransformType::Inclination;
                        break;
                    case SM::ControlBit::RotY:
                        transformType = XfUtils::TransformType::Angulation;
                        break;
                    case SM::ControlBit::RotZ:
                        transformType = XfUtils::TransformType::Rotation;
                        break;
                    case SM::ControlBit::MoveX:
                        transformType = XfUtils::TransformType::Mesial;
                        break;
                    case SM::ControlBit::MoveY:
                        transformType = XfUtils::TransformType::Buccal;
                        break;
                    case SM::ControlBit::MoveZ:
                        transformType = XfUtils::TransformType::Occlusal;
                        break;
                    default:
                        transformType = XfUtils::TransformType::Occlusal;
                    };
                    sign = XfUtils::getTransformValueSign( quadrant, transformType );
                    sign = plus ? sign : -sign;
                }
                else
                {
                    sign = plus ? 1 : -1;
                }
                if ( ( typeCompass & SM::ControlBit::RotMask ) != SM::ControlBit::None )
                    step = getRotStepLambda( speed );
                else if ( typeScreenMovement == ExperimentalCompassPlugin::ScreenMovementType::Rotation )
                    step = getRotStepLambda( speed );
                else
                    step = getMoveStepLambda( speed );
                return sign * step;
            } );
    }
}

struct CaseInfo
{
    std::string id;
    bool openedFromCMS = false;
};

struct CaseInfo sGetCaseInfo()
{
    if ( DataModel::isCaseOpenedFromCMS() )
        return { DataModel::Case::instance().getCloudCMSId(), true };

    return { DataModel::Case::instance().getCaseName(), false };
}

void sCustomizeForCasetype( Utils::CaseType type )
{
    // CaseOpened can arrive mid-frame (ProgressBar post-processing draws inside RibbonMenu::beginTopPanel_) and
    // rebuilding the schema there invalidates the containers the ribbon drawing code is iterating.
    MR::CommandLoop::appendCommand( [type]() { HelpersUI::updateRibbonMenuForCaseType( type ); } );
    // Libraries::LibrariesTeeth::instance().loadDefaultLibrary( type );
}

void sSaveCaseMetric( const bool openCase )
{
#ifdef VIEWER_ONLY
    if ( openCase )
    {
        const auto caseInfo = sGetCaseInfo();
        Logs::info( "Opened case {}{} in Doctor Viewer", caseInfo.id, caseInfo.openedFromCMS ? "" : " locally" );
    }
#else
    const auto& caseMetadata = DataModel::Case::instance().getCaseMetadata();
    if ( openCase )
    {
        const auto caseInfo = sGetCaseInfo();
        Logs::info(
            "Opened case {}{}, {} times", caseInfo.id, caseInfo.openedFromCMS ? "" : " locally",
            caseMetadata.openCaseCounter );

        Logs::metric( "case_opened_count", (float)caseMetadata.openCaseCounter );
    }
    else
    {
        const auto durationWorkWithCase = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now() - caseMetadata.openCaseTime );
        const auto caseInfo = sGetCaseInfo();

        std::optional<std::chrono::seconds> durationBetweenOpenAndLastSave;
        std::string durationBetweenOpenAndLastSaveText = ", case was not saved during the work";
        if ( caseMetadata.lastSavedTime )
        {
            durationBetweenOpenAndLastSave = std::chrono::duration_cast<std::chrono::seconds>(
                *caseMetadata.lastSavedTime - caseMetadata.openCaseTime );
            durationBetweenOpenAndLastSaveText = fmt::format(
                ", duration between open and last save: {} min, {} sec", durationBetweenOpenAndLastSave->count() / 60,
                durationBetweenOpenAndLastSave->count() % 60 );
        }
        Logs::info(
            "Closed case {} after {} min, {} sec{}", caseInfo.id, durationWorkWithCase.count() / 60,
            durationWorkWithCase.count() % 60, durationBetweenOpenAndLastSaveText );

        Logs::metric( "case_open_to_close_duration", (float)durationWorkWithCase.count() );
        if ( durationBetweenOpenAndLastSave )
            Logs::metric( "case_open_to_save_duration", (float)durationBetweenOpenAndLastSave->count() );
    }
#endif
}

// The objects of type T in the tree of root, root itself included: a tooth arrives and leaves with its attachments.
template <typename T>
std::vector<std::shared_ptr<T>> sObjectsOfTree( const std::shared_ptr<MR::Object>& root )
{
    auto res = MR::getAllObjectsInTree<T>( root.get(), MR::ObjectSelectivityType::Any );
    if ( auto object = std::dynamic_pointer_cast<T>( root ) )
        res.push_back( std::move( object ) );
    return res;
}

void sAddRemovePontic( const std::shared_ptr<DataModel::Pontic>& /*pontic*/, const bool /*add*/ )
{
    AppStatePlugin::instance()->stopMonitoringChangesTeethXf();
    AppStatePlugin::instance()->startMonitoringChangesTeethXf();

    // Re-subscribe mesh monitoring so a freshly added pontic is tracked for mesh changes too.
    AppStatePlugin::instance()->stopMonitoringChangesMesh();
    AppStatePlugin::instance()->startMonitoringChangesMesh();

    // restart OG if needed
    if ( const auto plugin = OcclusogramTeethPlugin::instance() )
    {
        if ( plugin->isActive() )
        {
            plugin->enable( false );
            plugin->enable( true );
        }
    }

    // reset gingiva data
    GingivaDeformPlugins::enable( false );
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( const auto fakeGingiva = DataModel::getFakeGingiva( DataModel::getActiveJawPair(), jawType ) )
            fakeGingiva->setMargins( {} );
    }
    GingivaDeformPlugins::enable( true );
}

void sApplyXfToJaws()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const int activeStageIndex = DataModel::getActiveStageIndex();
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( auto jaw = DataModel::getJaw( jawPair, jawType ) )
        {
            const MR::AffineXf3f jawXf =
                getJawTransform( jawPair, jawType, activeStageIndex, DataModel::isVirtualBiteApplied( jawPair ) );

            // teethXfChanged signals will be sent later, we do not want to send the same signals twice
            AppState::changeJawXf( jaw, jawXf );
        }
    }
}

} // namespace

AppStatePlugin::AppStatePlugin()
{
    sInstance = this;
    // xf set by whatever layer comes as one change, not as many of single objects
    TeethXf::setWatching(
        { .pause =
              []()
          {
              if ( auto* const plugin = instance() )
                  plugin->stopMonitoringChangesXf();
          },
          .resume =
              []()
          {
              if ( auto* const plugin = instance() )
                  plugin->startMonitoringChangesXf();
          } } );
}

AppStatePlugin::~AppStatePlugin()
{
    sInstance = nullptr;
}

AppStatePlugin* AppStatePlugin::instance()
{
    return sInstance;
}

void AppStatePlugin::init( MR::Viewer* _viewer )
{
    MR::ViewerPlugin::init( _viewer );
    MR::MultiListener<MR::PreDrawListener>::connect( viewer );

    sSetupEMRS();

    CommentsService::instance();
    // state of case by LCS changes with nobody touching window: button and label drawn by it are redrawn at once
    lcsCaseSyncConnection_ =
        WebServices::LCS::onCaseSyncStateChanged( [] { LastActivityTime::redrawWithoutActivity(); } );
#ifndef PATIENT_VIEWER
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            const auto& jawPair = DataModel::getActiveJawPair();
            if ( event.type() == Event::Type::CaseOpened )
            {
                AppState::resetWorkflowMode();

                sCustomizeForCasetype( jawPair->getCaseType() );
                GingivaDeformPlugins::enable( true );

                // the config wins over the colours read from the file, in every revision
                for ( int index = 0; index < DataModel::getJawPairCount(); ++index )
                    Coloring::applyDefaultAppearanceTree( DataModel::getJawPair( index ) );
                if ( sAttachmentProblemsFollowed() )
                {
                    attachmentColorsDirty_ = true;
                    stageIndependentProblemsDirty_ = true;
                }
                Coloring::setColorizeGingiva( jawPair, Coloring::isColorizeGingiva() );

                startMonitoringChanges();
                sApplyXfToJaws();
#ifdef VIEWER_ONLY
                if ( const auto plugin1view = std::dynamic_pointer_cast<MR::StatePlugin>(
                         MR::RibbonSchemaHolder::schema().items["Single View"].item ) )
                {
                    plugin1view->enable( true );
                }
#else
                if ( const auto plugin1view = std::dynamic_pointer_cast<MR::SetViewportConfigPresetMenuItem>(
                         MR::RibbonSchemaHolder::schema().items["Single Viewport"].item ) )
                {
                    plugin1view->action();
                }
#endif
                sSaveCaseMetric( true );

                sSetupVisibilityOnCaseOpened();

#ifdef VIEWER_ONLY
                // Not to depend on order the plugins connect to signal: repeated call changes nothing
                auto& biteJump = VirtualBiteController::instance();
                biteJump.applyOnCaseOpen();
                auto& stageController = DataModel::StageController::instance();
                const bool withBiteJump = biteJump.hasBiteJumpStage();
                if ( withBiteJump || !stageController.isFinalActive() )
                    (void)stageController.switchToFinal( withBiteJump );
#endif
#ifdef PATIENT_VIEWER
                // enable animation mode in staging player
                if ( const auto stagePlayerPlugin = StagePlayerPlugin::instance() )
                    stagePlayerPlugin->enableAnimatingMode( true );
#endif
                const auto currentStageIndex = DataModel::getActiveStageIndex();
                updateAllPonticsXf_( jawPair );
                sSetupVisibilityOnStageChanged( jawPair, currentStageIndex );
                CameraUtils::setFrontView( MR::Viewer::instance()->viewport().id );

                // last: availability of the configured items depends on the stage and visibility set up above
                sActivatePluginsOnCaseOpen();
            }
            else if ( event.type() == Event::Type::CaseClosed )
            {
                wasTeethEditingActive_ = false;
                stopMonitoringChanges();
                GingivaDeformPlugins::enable( false );
                sSaveCaseMetric( false );
            }
            else if ( event.type() == Event::Type::GingivaTypeChanged )
            {
                if ( const auto eventData = reinterpret_cast<EventDataGingivaTypeChanged*>( event.data() ) )
                    Visibility::showGingivaOfJawType( DataModel::getActiveJawPair(), eventData->jawType );
                // each deform plugin takes only the jaws set to its model, so both re-read the split
                sSwitchGingivaDeformPluginsAfterCommand( true );
                disconnectGingivaChangedMesh_();
                connectGingivaChangedMesh_();
                if ( sAttachmentProblemsFollowed() )
                    attachmentColorsDirty_ = true;
            }
            else if ( event.type() == Event::Type::RealGingivaChanged )
            {
                // a running plugin follows the change itself; one off for want of a zero stage comes on now
                sSwitchGingivaDeformPluginsAfterCommand( false );
            }
            else if ( event.type() == Event::Type::SceneObjectsReleased )
            {
                // the cache holds the released objects by reference; without this they pile up
                MR::SceneCache::invalidateAll();
            }
            else if ( event.type() == Event::Type::JawPairChanged )
            {
                stopMonitoringChanges();
                GingivaDeformPlugins::enable( false );
                GingivaDeformPlugins::enable( true );
                startMonitoringChanges();
                if ( sAttachmentProblemsFollowed() )
                {
                    attachmentColorsDirty_ = true;
                    stageIndependentProblemsDirty_ = true;
                }
                // Pair comes on its active stage, not on bite jump stage it may have been left on
                jawPair->setOnBiteJumpStage( false );
                sApplyXfToJaws();
                jawPair->setVisible( true );
            }
            else if ( event.type() == Event::Type::StageChanged )
            {
                const auto currentStageIndex = DataModel::getActiveStageIndex();

                // apply virtual bite from new stage to jaw
                sApplyXfToJaws();

                // collect all changed teeth xf and send TeethXfChanged only once with all teeth ids
                DentalContainer<MR::AffineXf3f> calculatedTeethXf = collectAllChangedTeethXf_();
                AppState::changeTeethXfWithGroupingXfSignals( DataModel::getTeeth( jawPair ), calculatedTeethXf, true );
                updateAllPonticsXf_( jawPair );
                if ( sAttachmentProblemsFollowed() )
                    attachmentColorsDirty_ = true;

                sSetupVisibilityOnStageChanged( jawPair, currentStageIndex );
                DentalBitset changedIds;
                if ( const auto eventData = reinterpret_cast<EventDataStageChanged*>( event.data() ) )
                {
                    changedIds = DataModel::getChangedPresentedStatusTeethIds(
                        jawPair, currentStageIndex, *eventData, DataModel::ExactToothType::Any );
                }
                for ( const auto tid : changedIds )
                {
                    if ( const auto tooth = DataModel::getTooth( jawPair, tid ) )
                    {
                        tooth->setVisible(
                            DataModel::isToothPresented( jawPair, tooth->getToothID(), currentStageIndex ) );
                    }
                }
            }
            else if ( event.type() == Event::Type::TeethStagingChanged )
            {
                // reset virtual bite
                if ( VirtualBiteController::instance().resetVirtualBiteIfNeeded() )
                {
                    sApplyXfToJaws();
                }

                // collect all changed teeth xf and send TeethXfChanged only once with all teeth ids
                DentalContainer<MR::AffineXf3f> calculatedTeethXf = collectAllChangedTeethXf_();
                AppState::changeTeethXfWithGroupingXfSignals( DataModel::getTeeth( jawPair ), calculatedTeethXf, true );
                updateAllPonticsXf_( jawPair );
            }
            else if ( event.type() == Event::Type::PonticsStagingChanged )
            {
                updateAllPonticsXf_( jawPair );
            }
            else if ( event.type() == Event::Type::WorkflowModeChanged )
            {
                // Off at once, inside the disabling of the plugin that left the mode, as that plugin used to
                // do itself: the next mode may turn the same tools on right after. On by a command of the
                // loop, after the plugin is done: the mode is set first of all, before the plugin moves to
                // the final stage and builds what the tools draw from
                sLeaveWorkflowMode( sToolsMode );
                sToolsMode = AppState::getWorkflowMode();
                sEnterWorkflowModeAtOnce( sToolsMode );
                MR::CommandLoop::appendCommand(
                    [mode = sToolsMode]
                    {
                        // left again before it came to this
                        if ( AppState::getWorkflowMode() == mode )
                            sEnterWorkflowMode( mode );
                    } );

                const bool leftTeethEditing = wasTeethEditingActive_ && !AppState::isTeethEditingActive();
                wasTeethEditingActive_ = AppState::isTeethEditingActive();
                // a jaw may have gained or lost its final position while editing, so its stage count is stale now
                if ( leftTeethEditing )
                    DataModel::initStageController( jawPair, true );
            }
            else if ( event.type() == Event::Type::TeethStatusChanged )
            {
                // coloring teeth by status and change visibility for Extracted teeth
                if ( const auto eventData = reinterpret_cast<EventDataTeethStatusChanged*>( event.data() ) )
                {
                    for ( const auto& it : eventData->oldStatuses )
                    {
                        if ( const auto tooth = DataModel::getTooth( jawPair, it.id() ) )
                            Coloring::setColorToothDefault( tooth );
                    }

                    {
                        // collect added or removed teeth
                        const auto currentStageIndex = DataModel::getActiveStageIndex();
                        const auto changedIds =
                            DataModel::getChangedPresentedStatusTeethIds( jawPair, currentStageIndex, *eventData );
                        for ( const auto tid : changedIds )
                        {
                            if ( const auto tooth = DataModel::getTooth( jawPair, tid ) )
                            {
                                tooth->setVisible(
                                    DataModel::isToothPresented( jawPair, tooth->getToothID(), currentStageIndex ) );
                            }
                        }
                    }
                }
            }
            else if ( event.type() == Event::Type::ObjectAdded )
            {
                if ( const auto eventData = reinterpret_cast<EventDataObjectAdded*>( event.data() ) )
                {
                    // undo and redo bring back an object that already has its look
                    const auto store = MR::HistoryStore::getViewerInstance();
                    if ( !store || !store->undoRedoInProgress() )
                        Coloring::applyDefaultAppearanceTree( eventData->object ); // fillers come with their children
                    const auto addedAttachments = sObjectsOfTree<DataModel::Attachment>( eventData->object );
                    for ( const auto& attachment : addedAttachments )
                    {
                        attachmentsXfConnections_.erase( attachment ); // just in case - it must not be there
                        attachmentsXfConnections_.emplace(
                            attachment,
                            attachment->worldXfChangedSignal.connect( [this, attachment]()
                                                                      { actionChangedAttachmentXf_( attachment ); } ) );
                    }
                    if ( !addedAttachments.empty() && sAttachmentProblemsFollowed() )
                    {
                        attachmentColorsDirty_ = true;
                        stageIndependentProblemsDirty_ = true;
                    }
                    // the monitoring restarts once for all the pontics that came
                    if ( const auto pontics = sObjectsOfTree<DataModel::Pontic>( eventData->object ); !pontics.empty() )
                    {
                        sAddRemovePontic( pontics.front(), true );
                    }
                }
            }
            else if ( event.type() == Event::Type::ObjectRemoved )
            {
                if ( const auto eventData = reinterpret_cast<EventDataObjectRemoved*>( event.data() ) )
                {
                    const auto removedAttachments = sObjectsOfTree<DataModel::Attachment>( eventData->object );
                    for ( const auto& attachment : removedAttachments )
                    {
                        attachmentsXfConnections_.erase( attachment );
                    }
                    if ( !removedAttachments.empty() && sAttachmentProblemsFollowed() )
                    {
                        attachmentColorsDirty_ = true;
                        stageIndependentProblemsDirty_ = true;
                    }
                    if ( const auto pontics = sObjectsOfTree<DataModel::Pontic>( eventData->object ); !pontics.empty() )
                    {
                        sAddRemovePontic( pontics.front(), false );
                    }
                }
            }
            else if (
                event.type() == Event::Type::AttachmentAvailabilityRangeChanged ||
                event.type() == Event::Type::AttachmentChecksChanged )
            {
                if ( sAttachmentProblemsFollowed() )
                {
                    attachmentColorsDirty_ = true;
                    stageIndependentProblemsDirty_ = true;
                }
            }
            else if ( event.type() == Event::Type::ConfigParamsChanged )
            {
                sSetupEMRS();
                setupLocaleAndRecalcItemSizes();
                AttachmentProblemsHighlight::instance().adoptConfigChanges();
                if ( sAttachmentProblemsFollowed() )
                {
                    attachmentColorsDirty_ = true;
                    stageIndependentProblemsDirty_ = true;
                }
                if ( !AttachmentsProblemsColoring::isEnabled() && highlightWasEnabled_ )
                {
                    AttachmentsProblemsColoring::paint( DataModel::getActiveJawPair(), {} );
                    highlightWasEnabled_ = false;
                }
            }
        },
        boost::signals2::at_front );
#endif
}

void AppStatePlugin::shutdown()
{
    // stop background tasks: the work of runInBackground is told first, so that it winds down meanwhile, and waited
    // for while what it uses - authorization, the data folder - still stands
    Threading::requestStop();
    WebServices::WebAuthorization::instance().stopAuthorizationTask();
    TaskManager::instance().stop();
    CommentsService::instance().shutdown();
    Threading::waitBackground();

    dataConnection_.disconnect();
    lcsCaseSyncConnection_.disconnect();
    MR::MultiListener<MR::PreDrawListener>::disconnect();
    progressKeepAwake_.reset();
    stopMonitoringChanges();

    Utils::Platform::unmountFolder( Application::dataFolder() );
}

void AppStatePlugin::refreshAttachmentProblemsHighlightOnceQuiet_( const bool settled )
{
    // a whole-plan check is too long to run inside a drag: it waits for the button to be let go and the changes to stop
    constexpr auto cQuietTime = std::chrono::milliseconds( 300 );
    if ( MR::getViewerInstance().mouseController().isPressedAny() )
        return;
    if ( !settled || std::chrono::steady_clock::now() - *lastHighlightedChange_ < cQuietTime )
    {
        // not redrawWithoutActivity: asked inside a frame, its unswapped frames never run out and the screen freezes
        if ( const auto activity = LastActivityTime::instance() )
            activity->skipCaseActivityFrames();
        MR::getViewerInstance().incrementForceRedrawFrames( 1, false );
        return;
    }
    lastHighlightedChange_.reset();
    if ( AttachmentProblemsHighlight::instance().followedByScene() )
        refreshAttachmentProblemsHighlight_();
}

void AppStatePlugin::refreshAttachmentProblemsHighlight_()
{
    const auto jawPair = DataModel::getActiveJawPair();
    const auto startTime = std::chrono::steady_clock::now();
    const auto problems = AttachmentsCorrectness::check(
        jawPair, AttachmentsCorrectness::sessionCheckSettings(), AttachmentsCorrectness::CheckLog::TraceSummary );
    AttachmentProblemsHighlight::instance().show( jawPair, problems );
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - startTime ).count();
    Logs::trace( "Attachments problem highlight, dialog closed: {} problem(s), {} ms", problems.size(), elapsed );
}

void AppStatePlugin::preDraw_()
{
    if ( Application::isDoctorViewer() )
        MR::ProgressBar::setup();

    // its steps and its finish wait for the main loop, which a hidden tab would put to sleep
    if ( MR::ProgressBar::isOrdered() != progressKeepAwake_.has_value() )
    {
        if ( progressKeepAwake_ )
            progressKeepAwake_.reset();
        else
            progressKeepAwake_.emplace();
    }

    const auto anim = AnimationWidget::instance();
    const float pos = anim ? anim->getPos() : 0.f;
    const bool settled = !anim || ( !anim->isPlaying() && pos == lastAnimationPos_ );
    lastAnimationPos_ = pos;
    if ( AttachmentProblemsHighlight::instance().takeRefreshRequest() )
        attachmentColorsDirty_ = true;
    if ( attachmentColorsDirty_ && AttachmentProblemsHighlight::instance().followedByScene() )
        lastHighlightedChange_ = std::chrono::steady_clock::now();
    if ( lastHighlightedChange_ )
        refreshAttachmentProblemsHighlightOnceQuiet_( settled );
    if ( attachmentColorsDirty_ )
    {
        if ( settled )
        {
            attachmentColorsDirty_ = false;
            if ( AttachmentsProblemsColoring::isEnabled() )
            {
                const auto pair = DataModel::getActiveJawPair();
                const auto checkSettings = AttachmentsCorrectness::sessionCheckSettings();
                if ( stageIndependentProblemsDirty_ )
                {
                    stageIndependentProblems_ = AttachmentsCorrectness::checkStageIndependent( pair, checkSettings );
                    stageIndependentProblemsDirty_ = false;
                }
                const auto startTime = std::chrono::steady_clock::now();
                auto problems = stageIndependentProblems_;
                const auto shown =
                    AttachmentsCorrectness::checkShown( pair, AppUtils::getCurrentStage(), checkSettings );
                problems.insert( problems.end(), shown.begin(), shown.end() );
                AttachmentsProblemsColoring::paint( pair, problems );
                highlightWasEnabled_ = true;
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                         std::chrono::steady_clock::now() - startTime )
                                         .count();
                Logs::trace(
                    "Attachments scene highlight: {} problem(s) at stage {}, {} ms", problems.size(),
                    AppUtils::getCurrentStage(), elapsed );
            }
        }
    }

    AttachmentProblemsHighlight::instance().updateOutlines();

    for ( const std::shared_ptr<DataModel::JawScan>& jawScan : DataModel::getActiveJawScans() )
    {
        if ( jawScan && jawScan->isSelected() && jawScan->getColoringType() != MR::ColoringType::SolidColor )
            jawScan->setColoringType( MR::ColoringType::SolidColor );
    }
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( DataModel::getActiveJawPair() ) )
    {
        if ( tooth->isSelected() && tooth->getColoringType() != MR::ColoringType::SolidColor )
        {
            tooth->setDentalMaterial( DentalMaterials::getMaterialTooth() );
            tooth->setColoringType( MR::ColoringType::SolidColor );
        }
    }
}

void AppStatePlugin::startMonitoringChanges()
{
    stopMonitoringChanges();
    TeethContacts::CachedContactsCalculator::instanceRef().start();
    startMonitoringChangesXf();
    startMonitoringChangesMesh();
}

void AppStatePlugin::stopMonitoringChanges()
{
    stopMonitoringChangesXf();
    stopMonitoringChangesMesh();
    TeethContacts::CachedContactsCalculator::instanceRef().stop();
}

void AppStatePlugin::startMonitoringChangesXf()
{
    stopMonitoringChangesXf();
    connectTeethChangedXf_();
    connectJawsChangedXf_();
    connectAttachmentsChangedXf_();
}

void AppStatePlugin::stopMonitoringChangesXf()
{
    disconnectTeethChangedXf_();
    disconnectJawsChangedXf_();
    disconnectAttachmentsChangedXf_();
}

void AppStatePlugin::startMonitoringChangesTeethXf()
{
    stopMonitoringChangesTeethXf();
    connectTeethChangedXf_();
}

void AppStatePlugin::stopMonitoringChangesTeethXf()
{
    disconnectTeethChangedXf_();
}

void AppStatePlugin::startMonitoringChangesJawXf()
{
    stopMonitoringChangesJawXf();
    connectJawsChangedXf_();
}

void AppStatePlugin::stopMonitoringChangesJawXf()
{
    disconnectJawsChangedXf_();
}

void AppStatePlugin::startMonitoringChangesMesh()
{
    stopMonitoringChangesMesh();
    connectTeethChangedMesh_();
    connectGingivaChangedMesh_();
}

void AppStatePlugin::stopMonitoringChangesMesh()
{
    disconnectTeethChangedMesh_();
    disconnectGingivaChangedMesh_();
}

void AppStatePlugin::setupLocaleAndRecalcItemSizes()
{
    // SP:: apply SI config setting
    auto lang = MLHelpers::getConfig<std::string, "technical.personal.Language">();
    // SP:: support old names
    if ( lang == "english" )
        lang = "en";
    if ( lang == "russian" )
        lang = "ru";

    MR::Locale::set( lang );
    MR::RibbonSchemaLoader::recalcItemSizes();
    MR::RibbonSchemaHolder::schema().updateCaptions();
}

void AppStatePlugin::actionChangedToothXf_( const std::shared_ptr<DataModel::Tooth>& tooth )
{
    if ( sAttachmentProblemsFollowed() )
        attachmentColorsDirty_ = true;
    if ( !tooth->isXfChanging() )
        return; // if changed xf of parent object we do not send signal

    EventDataTeethChanged eventData;
    eventData.toothIds.insert( tooth->getToothID() );
    if ( const auto pontic = std::dynamic_pointer_cast<DataModel::Pontic>( tooth ) )
        DataModel::signal()( { Event::Type::PonticsXfChanged, &eventData } );
    else
        DataModel::signal()( { Event::Type::TeethXfChanged, &eventData } );
}

void AppStatePlugin::actionChangedJawXf_( const std::shared_ptr<DataModel::Jaw>& jaw )
{
    if ( !jaw->isXfChanging() )
        return; // if changed xf of parent object we do not send signal

    EventDataJawXfChanged eventData;
    eventData.jawType = jaw->getJawType();
    DataModel::signal()( { Event::Type::JawXfChanged, &eventData } );
}

void AppStatePlugin::actionChangedTeethMesh_( const ToothID toothId )
{
    if ( sAttachmentProblemsFollowed() )
    {
        attachmentColorsDirty_ = true;
        stageIndependentProblemsDirty_ = true;
    }
    EventDataTeethChanged eventData;
    eventData.toothIds.insert( toothId );
    DataModel::signal()( { Event::Type::TeethMeshChanged, &eventData } );
}

void AppStatePlugin::actionChangedAttachmentXf_( const std::shared_ptr<DataModel::Attachment>& attachment )
{
    if ( sAttachmentProblemsFollowed() )
        attachmentColorsDirty_ = true;
    if ( !attachment->isXfChanging() )
        return; // if changed xf of parent object we do not send signal

    if ( sAttachmentProblemsFollowed() )
        stageIndependentProblemsDirty_ = true;

    EventDataAttachmentXfChanged eventData;
    eventData.attachment = attachment;
    DataModel::signal()( { Event::Type::AttachmentXfChanged, &eventData } );
}

void AppStatePlugin::connectTeethChangedXf_()
{
    for ( const std::shared_ptr<DataModel::Tooth>& tooth :
          DataModel::getTeeth( DataModel::getActiveJawPair(), JawType::Unknown, DataModel::ExactToothType::Any ) )
    {
        teethXfConnections_.emplace_back(
            tooth->worldXfChangedSignal.connect( [this, tooth]() { actionChangedToothXf_( tooth ); } ) );
    }
}

void AppStatePlugin::connectJawsChangedXf_()
{
    for ( auto jawType : DataModel::getJawTypes( DataModel::getActiveJawPair() ) )
    {
        auto jaw = DataModel::getJaw( DataModel::getActiveJawPair(), jawType );
        jawsXfConnections_.emplace_back(
            jaw->worldXfChangedSignal.connect( [this, jaw]() { actionChangedJawXf_( jaw ); } ) );
    }
}

void AppStatePlugin::connectAttachmentsChangedXf_()
{
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( DataModel::getActiveJawPair() ) )
    {
        for ( const std::shared_ptr<DataModel::Attachment>& attachment : DataModel::getAttachments( tooth ) )
        {
            attachmentsXfConnections_.emplace(
                attachment,
                attachment->worldXfChangedSignal.connect( [this, attachment]()
                                                          { actionChangedAttachmentXf_( attachment ); } ) );
        }
    }
}

void AppStatePlugin::connectTeethChangedMesh_()
{
    // Include pontics (Any): their mesh changes too (e.g. positioning), and consumers like the
    // fake gingiva and the occlusogram must react to it the same way they do for teeth.
    for ( const std::shared_ptr<DataModel::Tooth>& tooth :
          DataModel::getTeeth( DataModel::getActiveJawPair(), JawType::Unknown, DataModel::ExactToothType::Any ) )
    {
        teethMeshUpdateConnections_.emplace_back( tooth->meshChangedSignal.connect(
            [this, tooth]( uint32_t ) { actionChangedTeethMesh_( tooth->getToothID() ); } ) );
    }
}

void AppStatePlugin::disconnectTeethChangedXf_()
{
    for ( auto i = 0; i < teethXfConnections_.size(); ++i )
        teethXfConnections_[i].disconnect();
    teethXfConnections_.clear();
}

void AppStatePlugin::disconnectJawsChangedXf_()
{
    for ( auto i = 0; i < jawsXfConnections_.size(); ++i )
        jawsXfConnections_[i].disconnect();
    jawsXfConnections_.clear();
}

void AppStatePlugin::disconnectAttachmentsChangedXf_()
{
    for ( auto& [attach, connection] : attachmentsXfConnections_ )
        connection.disconnect();
    attachmentsXfConnections_.clear();
}

void AppStatePlugin::disconnectTeethChangedMesh_()
{
    for ( auto i = 0; i < teethMeshUpdateConnections_.size(); ++i )
        teethMeshUpdateConnections_[i].disconnect();
    teethMeshUpdateConnections_.clear();
}

void AppStatePlugin::connectGingivaChangedMesh_()
{
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto gingiva = DataModel::getGingiva( DataModel::getActiveJawPair(), jawType );
        if ( !gingiva )
            continue;
        gingivaMeshConnections_.emplace_back( gingiva->meshChangedSignal.connect(
            [this]( uint32_t )
            {
                if ( sAttachmentProblemsFollowed() )
                    attachmentColorsDirty_ = true;
            } ) );
    }
}

void AppStatePlugin::disconnectGingivaChangedMesh_()
{
    for ( auto& connection : gingivaMeshConnections_ )
        connection.disconnect();
    gingivaMeshConnections_.clear();
}

DentalContainer<MR::AffineXf3f> AppStatePlugin::collectAllChangedTeethXf_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const int activeStageIndex = DataModel::getActiveStageIndex();

    DentalContainer<MR::AffineXf3f> calculatedTeethXf;
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair ) )
    {
        if ( AppState::getWorkflowMode() == AppState::WorkflowMode::FinalPosition )
            calculatedTeethXf[tooth->getToothID()] = tooth->getStages().getFinalXf();
        else
            calculatedTeethXf[tooth->getToothID()] = DataModel::calcToothStageTransform( tooth, activeStageIndex );
    }

    return calculatedTeethXf;
}

DentalContainer<MR::AffineXf3f> AppStatePlugin::collectAllChangedPonticsXf_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const int activeStageIndex = DataModel::getActiveStageIndex();

    DentalContainer<MR::AffineXf3f> calculatedTeethXf;
    for ( const std::shared_ptr<DataModel::Pontic>& pontic : DataModel::getPontics( jawPair ) )
    {
        if ( auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( pontic ) )
        {
            if ( AppState::getWorkflowMode() == AppState::WorkflowMode::FinalPosition )
                calculatedTeethXf[tooth->getToothID()] = tooth->getStages().getFinalXf();
            else
                calculatedTeethXf[tooth->getToothID()] = DataModel::calcToothStageTransform( tooth, activeStageIndex );
        }
    }

    return calculatedTeethXf;
}

void AppStatePlugin::updateAllPonticsXf_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    AppState::changePonticsXfWithGroupingXfSignals(
        DataModel::getPontics( jawPair ), collectAllChangedPonticsXf_(), true );
}

MRVIEWER_PLUGIN_REGISTRATION( AppStatePlugin )

namespace AppState
{

DentalBitset changeTeethXfWithGroupingXfSignals(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms,
    const bool sendSignal )
{
    return TeethXf::setTeethXf( teeth, transforms, sendSignal );
}

DentalBitset changePonticsXfWithGroupingXfSignals(
    const DentalContainer<std::shared_ptr<DataModel::Pontic>>& pontics,
    const DentalContainer<MR::AffineXf3f>& transforms, const bool sendSignal )
{
    const auto appStatePlugin = AppStatePlugin::instance();
    if ( appStatePlugin )
        appStatePlugin->stopMonitoringChangesXf();

    DentalBitset changedIdsXf;
    for ( const std::shared_ptr<DataModel::Pontic>& pontic : pontics )
    {
        const auto tid = pontic->getToothID();
        if ( transforms.index()[tid] )
        {
            const MR::AffineXf3f& xf = transforms[tid];
            if ( pontic->xf() != xf )
            {
                pontic->setXf( xf );
                changedIdsXf.insert( tid );
            }
        }
    }

    // restart sending change xf signals for plugins
    if ( appStatePlugin )
        appStatePlugin->startMonitoringChangesXf();

    if ( sendSignal && !changedIdsXf.empty() )
    {
        EventDataTeethChanged eventData{ changedIdsXf };
        DataModel::signal()( { Event::Type::PonticsXfChanged, &eventData } );
    }
    return changedIdsXf;
}

bool changeJawXf(
    const std::shared_ptr<DataModel::Jaw>& jaw, const MR::AffineXf3f& jawTransform, const bool sendSignal )
{
    if ( !jaw || jaw->xf() == jawTransform )
        return false;

    const auto appStatePlugin = AppStatePlugin::instance();
    if ( appStatePlugin )
        appStatePlugin->stopMonitoringChangesXf();

    jaw->setXf( jawTransform );

    // restart sending change xf signals for plugins
    if ( appStatePlugin )
        appStatePlugin->startMonitoringChangesXf();

    if ( sendSignal )
    {
        EventDataJawXfChanged eventData{ jaw->getJawType() };
        DataModel::signal()( { Event::Type::JawXfChanged, &eventData } );
    }
    return true;
}

void setupTeethVisibilityDefault( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Visibility::setTeethVisibleByPresence( jawPair, 0 );
}

void setWorkflowMode( const WorkflowMode mode )
{
    if ( _workflowMode == mode )
        return;
    _workflowMode = mode;
    DataModel::signal()( Event::Type::WorkflowModeChanged );
}

WorkflowMode getWorkflowMode()
{
    return _workflowMode;
}

void resetWorkflowMode()
{
    setWorkflowMode( WorkflowMode::Default );
}

bool isTeethEditingActive()
{
    return _workflowMode == WorkflowMode::FinalPosition || _workflowMode == WorkflowMode::Staging;
}

} // namespace AppState
