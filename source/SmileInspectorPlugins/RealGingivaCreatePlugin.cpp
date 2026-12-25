#include "RealGingivaCreatePlugin.h"

#include "FastForwardPlugin.h"
#include "WorkflowPlugin.h"

#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/GingivaModelSwitch.h"
#include "SmileInspectorCommonPlugins/HistoryActions.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/PlatformUI.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/Workflow/WorkflowStepRealGingivaGenerator.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/GingivaScan.h"
#include "DataModel/RealGingiva.h"

#include "MRMesh/MRRegionBoundary.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRI18n.h"
#include "MRViewer/MRLocale.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{

enum class MarginSmoothingMethod
{
    Off,
    Standard,
    Gentle,
    KeepContacts
};

constexpr int cStandardMarginSmoothIterations = 20;
constexpr int cGentleMarginSmoothIterations = 10;
constexpr float cKeepContactsNeighbourFade = 1.f; // mm

MarginSmoothingMethod sMarginSmoothingMethod( const DataModel::MarginCorrectionParams& marginParams )
{
    if ( !marginParams.enabled || marginParams.smoothIterations <= 0 )
        return MarginSmoothingMethod::Off;
    if ( marginParams.neighbourFade > 0.f )
        return MarginSmoothingMethod::KeepContacts;
    return marginParams.smoothIterations < cStandardMarginSmoothIterations ? MarginSmoothingMethod::Gentle
                                                                           : MarginSmoothingMethod::Standard;
}

void sSetMarginSmoothingMethod( const MarginSmoothingMethod method, DataModel::MarginCorrectionParams& marginParams )
{
    marginParams.enabled = method != MarginSmoothingMethod::Off;
    if ( !marginParams.enabled )
        return;
    marginParams.smoothIterations =
        method == MarginSmoothingMethod::Gentle ? cGentleMarginSmoothIterations : cStandardMarginSmoothIterations;
    marginParams.neighbourFade = method == MarginSmoothingMethod::KeepContacts ? cKeepContactsNeighbourFade : 0.f;
}

bool sDrawMarginSmoothingCombo( DataModel::MarginCorrectionParams& marginParams )
{
    const std::vector<std::string> methodNames{
        s_tr( "Off" ), s_tr( "Standard" ), s_tr( "Gentle" ), s_tr( "Keep contacts" ) };
    const std::vector<std::string> methodTooltips{
        s_tr( "The margin line is left as the scan has it." ),
        s_tr( "The margin line is smoothed along each tooth and laid back onto it." ),
        s_tr( "The margin line is smoothed by half as many passes." ),
        s_tr(
            "As Standard, but where two teeth meet the margin line stays as it is, so the gingiva between them "
            "is not squeezed." ) };
    const int shownIndex = int( sMarginSmoothingMethod( marginParams ) );
    int methodIndex = shownIndex;
    // a click on the item already shown keeps a value of the config that no method has
    if ( !SI::UI::combo( _tr( "Margin smoothing" ), &methodIndex, methodNames, true, methodTooltips ) ||
         methodIndex == shownIndex )
        return false;
    sSetMarginSmoothingMethod( MarginSmoothingMethod( methodIndex ), marginParams );
    return true;
}

std::string sBuildFailureText( const JawType jawType )
{
    return jawType == JawType::Upper
        ? s_tr( "The gingiva of the upper jaw could not be built along its cutting line." )
        : s_tr( "The gingiva of the lower jaw could not be built along its cutting line." );
}

void sShowBuildError( const std::string& error )
{
    HelpersUI::ImGuiShowModalDialog(
        HelpersUI::ModalDialogType::Error, s_tr( "The real gingiva was not built" ), error );
}

void sShowBuildErrorUnlessCanceled( const MR::Expected<void>& applied )
{
    if ( !applied && applied.error() != MR::stringOperationCanceled() )
        sShowBuildError( applied.error() );
}

const MR::Mesh* sGingivaScanMesh( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const auto gingivaScan = DataModel::getGingivaScan( jawPair, jawType );
    return gingivaScan ? gingivaScan->meshPtr() : nullptr;
}

// an undo can give a scan another mesh while the plugin is open, and the line's vertices are of the mesh it was laid on
bool sTakenFromCurrentScans(
    const RealGingiva::TrimlineSources& sources, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const JawType jawType )
{
    const auto jawScan = DataModel::getJawScan( jawPair, jawType );
    return sources.gingivaScanMesh.get() == sGingivaScanMesh( jawPair, jawType ) && jawScan &&
        sources.jawScanMesh.get() == jawScan->meshPtr();
}

// in the order of each enum
const std::vector<std::string> cFillMetricNames{
    _t( "Circumscribed circles" ), _t( "Universal" ), _t( "Complex" ), _t( "Least dihedral angle" ) };
const std::vector<std::string> cUnderToothSmoothingNames{ _t( "Membrane" ), _t( "Curvature" ), _t( "Relax only" ) };

std::vector<std::string> sTranslate( const std::vector<std::string>& names )
{
    return MR::Locale::translateAll( names, MR::Locale::findDomain( SMILEINSPECTOR_I18N_DOMAIN ) );
}

float sRightHalfOfRow()
{
    return ImGui::GetCursorPosX() + 0.5f * ImGui::GetContentRegionAvail().x;
}

// Question about jaw left not built along its current line and settings; @p text says what is asked
HelpersUI::ModalDialogData sUnbuiltJawDialog( const JawType jawType, std::string text )
{
    HelpersUI::ModalDialogData dialog;
    dialog.name = jawType == JawType::Upper ? s_tr( "The gingiva of the upper jaw is not built" )
                                            : s_tr( "The gingiva of the lower jaw is not built" );
    dialog.texts = { std::move( text ) };
    return dialog;
}

Workflow::RealGingivaGenerator::Step* sStep()
{
    return dynamic_cast<Workflow::RealGingivaGenerator::Step*>( Workflow::getStep( WorkflowType::RealGingiva ) );
}

// with nothing to build: chosen jaw if it has gingiva or scan to show, else first such jaw, else chosen one
JawType sJawToShow( const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<JawType>& jawTypes )
{
    const auto hasSomethingToShow = [&jawPair]( const JawType jawType )
    {
        return DataModel::hasZeroStageGingiva( jawPair, jawType ) || RealGingiva::canBuildZeroStage( jawPair, jawType );
    };
    const JawType chosenJaw = ActiveJaw::jaw();
    if ( std::ranges::find( jawTypes, chosenJaw ) != jawTypes.end() && hasSomethingToShow( chosenJaw ) )
        return chosenJaw;
    for ( const JawType jawType : jawTypes )
    {
        if ( hasSomethingToShow( jawType ) )
            return jawType;
    }
    return chosenJaw;
}

} // namespace

RealGingivaCreatePlugin::RealGingivaCreatePlugin() : SmileBasePlugin( "Real Gingiva Create", WorkflowType::RealGingiva )
{}

RealGingivaCreatePlugin::~RealGingivaCreatePlugin() noexcept
{
    lineLayoutTasks_.wait();
}

void RealGingivaCreatePlugin::showJaw_( const JawType jawType )
{
    keyPointsEditor_.stop();
    loadJawParams_( jawType );
    setCameraOnEnable_();
    if ( DataModel::hasZeroStageGingiva( jawPair_, jawType ) && !needsBuild_( jawType ) )
        showPreview_();
    else
        showLine_();
}

void RealGingivaCreatePlugin::loadJawParams_( const JawType jawType )
{
    const auto savedTrimline = DataModel::getRealGingivaTrimline( jawPair_, jawType );
    params_.initialTrimline = savedTrimline ? savedTrimline->params : configParams_.initialTrimline;
    loadZeroStageParams_( jawType );
}

void RealGingivaCreatePlugin::loadZeroStageParams_( const JawType jawType )
{
    const auto realGingiva = DataModel::getRealGingiva( jawPair_, jawType );
    const auto zeroStage = realGingiva ? realGingiva->getZeroStage() : nullptr;
    params_.zeroStage = zeroStage ? zeroStage->getParams() : configParams_.zeroStage;
}

void RealGingivaCreatePlugin::showLine_()
{
    previewing_ = false;
    rebuildPreviewOnRelease_ = false;
    leaveBothJaws_();
    // narrows a choice of both jaws to the active one, whose JawTypeSelected then finds nothing to do
    updateJawUsage_();
    applyJawVisibility_();
    openLine_( activeJaw_ );
}

void RealGingivaCreatePlugin::showPreview_()
{
    forgetLineLayouts_();
    keyPointsEditor_.stop();
    previewing_ = true;
    updateJawUsage_();
    applyJawVisibility_();
}

ActiveJaw::Usage RealGingivaCreatePlugin::jawUsage_() const
{
    return previewing_ ? ActiveJaw::Usage::Both : ActiveJaw::Usage::Single;
}

std::optional<JawType> RealGingivaCreatePlugin::jawPreferred_() const
{
    // as the plugin opens the jaw is its own choice, made in onSmilePluginEnable_
    return isActive() ? std::optional<JawType>( activeJaw_ ) : std::nullopt;
}

void RealGingivaCreatePlugin::applyJawVisibility_()
{
    for ( const JawType jawType : DataModel::getActiveJawTypes() )
    {
        const bool previewedJaw = previewing_ && ( jawType == activeJaw_ || bothJawsShown_ );
        const bool editedJaw = !previewing_ && jawType == activeJaw_;
        Visibility::setGingivaScanVisible( editedJaw, jawPair_, jawType );
        Visibility::setCrownsTreeVisible( editedJaw, jawPair_, jawType );
        Visibility::setTeethTreeVisible( previewedJaw, jawPair_, jawType );
        // showGingivaOfJawType only hands the jaw's shown gingiva on, and the plugin hid it when it left the jaw
        if ( previewedJaw )
            Visibility::showGingivaOfJawType( jawPair_, jawType );
        Visibility::setGingivaVisible( previewedJaw, jawPair_, jawType );
    }
}

void RealGingivaCreatePlugin::openLine_( const JawType jawType )
{
    if ( jawTrimlines_.contains( jawType ) )
        startEditing_( jawType );
    else
        layOutLine_( jawType, DataModel::getRealGingivaTrimline( jawPair_, jawType ) );
}

void RealGingivaCreatePlugin::layOutLine_(
    const JawType jawType, std::optional<DataModel::RealGingivaTrimline> savedTrimline )
{
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        s_tr( "Lay out the cutting line" ).c_str(),
        [this, jawType, jawPair = jawPair_, savedTrimline = std::move( savedTrimline ),
         lineParams = params_.initialTrimline]() -> std::function<void()>
        {
            auto trimline = std::make_shared<MR::Expected<RealGingiva::InitialTrimline>>(
                RealGingiva::layOutLine( jawPair, jawType, savedTrimline ? &*savedTrimline : nullptr, lineParams ) );
            return [this, jawType, trimline]()
            {
                onLineLaidOut_( jawType, std::move( *trimline ), false );
            };
        } );
}

void RealGingivaCreatePlugin::onLineLaidOut_(
    const JawType jawType, MR::Expected<RealGingiva::InitialTrimline> trimline, const bool saveAsStep )
{
    if ( !isActive() || jawType != activeJaw_ )
    {
        Logs::info( "Real gingiva: the cutting line of the {} jaw came after its editing ended", toString( jawType ) );
    }
    else if ( !trimline )
    {
        Logs::error( "Real gingiva of the {} jaw: {}", toString( jawType ), trimline.error() );
        MR::pushNotification(
            { .text = s_tr( "The cutting line could not be laid out on this jaw" ),
              .type = MR::NotificationType::Error } );
    }
    else
    {
        Logs::info(
            "Real gingiva: the {} jaw is ready to edit, {} line points", toString( jawType ),
            trimline->keyVerts.size() );
        const RealGingiva::InitialTrimline& laidOutTrimline =
            jawTrimlines_.insert_or_assign( jawType, std::move( *trimline ) ).first->second;
        if ( saveAsStep )
            saveLine_( jawType, laidOutTrimline, _t( "Rebuild the cutting line" ) );
        else if ( !DataModel::getRealGingivaTrimline( jawPair_, jawType ) )
            saveLine_( jawType, laidOutTrimline, std::nullopt );
        startEditing_( jawType );
    }
}

bool RealGingivaCreatePlugin::onSmilePluginEnable_()
{
    configParams_ = MLHelpers::getConfig<ConfigParams, "technical.Plugins.RealGingiva">();
    params_ = configParams_;
    jawPair_ = DataModel::getActiveJawPair();
    fillMetricNames_ = sTranslate( cFillMetricNames );
    underToothSmoothingNames_ = sTranslate( cUnderToothSmoothingNames );

    const std::vector<JawType> jawTypes = DataModel::getActiveJawTypes();
    if ( jawTypes.empty() )
        return false;
    leaveWithoutBuild_ = false;
    reviewSkipped_ = false;
    jawsPassedByNext_.clear();
    activeJaw_ = nextJawToBuild_();
    const bool nothingToBuild = activeJaw_ == JawType::Unknown;
    if ( nothingToBuild )
        activeJaw_ = sJawToShow( jawPair_, jawTypes );
    if ( std::ranges::find( jawTypes, activeJaw_ ) == jawTypes.end() )
        activeJaw_ = jawTypes.front();
    ActiveJaw::set( activeJaw_ );

    showJaw_( activeJaw_ );
    if ( nothingToBuild && configParams_.reviewResultOnNext )
        showResultForReview_();
    if ( const auto step = sStep() )
        step->setStartWork( [this]() { isFastForwardInProgress() ? buildForRun_() : passActiveJaw_(); } );
    return true;
}

bool RealGingivaCreatePlugin::onSmilePluginDisable_()
{
    if ( const auto step = sStep() )
        step->setStartWork( std::nullopt );
    forgetLineLayouts_();
    // the layout reads the scans of the pair, which may go with the case once the plugin is closed
    lineLayoutTasks_.wait();
    keyPointsEditor_.stop();
    jawTrimlines_.clear();
    trimlineSources_.clear();
    changedJaws_.clear();
    jawsPassedByNext_.clear();
    previewing_ = false;
    bothJawsShown_ = false;
    rebuildPreviewOnRelease_ = false;
    return true;
}

void RealGingivaCreatePlugin::visibilityOnEnable_()
{
    Visibility::setArchesVisible( false, jawPair_ );
    // the jaw scan hides the gingiva scan the line is drawn on, and the crowns drawn beside it
    Visibility::setJawScansVisible( false, jawPair_ );
    applyJawVisibility_();
}

void RealGingivaCreatePlugin::visibilityOnDisable_()
{
    SmileBasePlugin::visibilityOnDisable_();
    // the gingiva put back is that of the model each jaw was set to while the plugin was open
    for ( const JawType jawType : DataModel::getActiveJawTypes() )
        Visibility::showGingivaOfJawType( jawPair_, jawType );
}

void RealGingivaCreatePlugin::setCameraOnEnable_()
{
    if ( bothJawsShown_ )
        CameraUtils::setFrontView( viewer->viewport().id );
    else if ( activeJaw_ == JawType::Upper )
        CameraUtils::setBottomView( viewer->viewport().id );
    else
        CameraUtils::setTopView( viewer->viewport().id );
}

void RealGingivaCreatePlugin::startEditing_( const JawType jawType )
{
    const auto gingivaScan = DataModel::getGingivaScan( jawPair_, jawType );
    if ( !gingivaScan || !gingivaScan->meshPtr() )
        return;

    RealGingiva::InitialTrimline& trimline = jawTrimlines_.at( jawType );
    keyPointsEditor_.start(
        gingivaScan, trimline.keyVerts,
        { .forbiddenVerts = trimline.forbiddenVerts,
          .forbiddenFaces = MR::getIncidentFaces( gingivaScan->meshPtr()->topology, trimline.forbiddenVerts ),
          .lineWidth = params_.lineWidth,
          .lineColor = params_.lineColor,
          .onKeyVertsChanged =
              [this, jawType, &trimline]( const std::vector<MR::VertId>& keyVerts )
          {
              forgetLineLayouts_();
              trimline.keyVerts = keyVerts;
              markChanged_( jawType );
              saveLine_( jawType, trimline, _t( "Edit the cutting line" ) );
          },
          // a layout coming in mid-drag would start the editor anew and drop the point held
          .onPointGrabbed = std::bind_front( &RealGingivaCreatePlugin::forgetLineLayouts_, this ) } );
}

void RealGingivaCreatePlugin::saveLine_(
    const JawType jawType, const RealGingiva::InitialTrimline& trimline, const std::optional<std::string>& historyName )
{
    const MR::Mesh* scanMesh = sGingivaScanMesh( jawPair_, jawType );
    if ( !scanMesh )
        return;
    setSavedLine_( jawType, RealGingiva::makeSavedTrimline( *scanMesh, trimline ), historyName );
}

void RealGingivaCreatePlugin::setSavedLine_(
    const JawType jawType, std::optional<DataModel::RealGingivaTrimline> savedTrimline,
    const std::optional<std::string>& historyName )
{
    savingLine_ = true;
    if ( historyName )
        SI::HistoryActions::setRealGingivaTrimlineWithHistory(
            jawPair_, jawType, std::move( savedTrimline ), *historyName );
    else
        DataModel::setRealGingivaTrimline( jawPair_, jawType, std::move( savedTrimline ) );
    savingLine_ = false;
}

void RealGingivaCreatePlugin::onTrimlineChanged_( const JawType jawType )
{
    if ( savingLine_ )
        return;
    if ( jawType == activeJaw_ )
    {
        forgetLineLayouts_();
        keyPointsEditor_.stop();
        if ( const auto savedTrimline = DataModel::getRealGingivaTrimline( jawPair_, jawType ) )
            params_.initialTrimline = savedTrimline->params;
    }
    if ( !restoreHeldLine_( jawType ) )
        jawTrimlines_.erase( jawType );
    if ( jawType == activeJaw_ && !previewing_ )
        openLine_( jawType );
}

bool RealGingivaCreatePlugin::restoreHeldLine_( const JawType jawType )
{
    const auto heldIt = jawTrimlines_.find( jawType );
    const auto savedTrimline = DataModel::getRealGingivaTrimline( jawPair_, jawType );
    const MR::Mesh* scanMesh = sGingivaScanMesh( jawPair_, jawType );
    return heldIt != jawTrimlines_.end() && savedTrimline && scanMesh &&
        RealGingiva::restoreKeyVerts( *scanMesh, *savedTrimline, heldIt->second );
}

void RealGingivaCreatePlugin::onJawSelected_( const JawType jawType )
{
    if ( jawType == JawType::Unknown )
    {
        showBothJaws_();
        return;
    }
    const bool bothWereShown = leaveBothJaws_();
    if ( jawType != activeJaw_ )
        goToJaw_( jawType );
    else if ( bothWereShown )
        applyJawVisibility_();
}

bool RealGingivaCreatePlugin::leaveBothJaws_()
{
    if ( !std::exchange( bothJawsShown_, false ) )
        return false;
    setCameraOnEnable_();
    return true;
}

void RealGingivaCreatePlugin::showBothJaws_()
{
    if ( bothJawsShown_ )
        return;
    // the line is edited on one jaw only, and the usage lets nothing choose both then
    if ( !previewing_ )
    {
        Logs::warn(
            "Real gingiva: both jaws chosen while the cutting line is edited, the {} jaw kept",
            toString( activeJaw_ ) );
        ActiveJaw::set( activeJaw_ );
        return;
    }
    bothJawsShown_ = true;
    setCameraOnEnable_();
    applyJawVisibility_();
}

void RealGingivaCreatePlugin::goToJaw_( const JawType jawType )
{
    if ( jawType == JawType::Unknown || jawType == activeJaw_ )
        return;
    if ( activeJawNeedsBuild_() )
        askToBuildLeftJaw_( jawType );
    else
        switchToJaw_( jawType, false );
}

bool RealGingivaCreatePlugin::activeJawNeedsBuild_() const
{
    // jaw Next went on from without building is not asked about on switch either
    return nextBuilds_( activeJaw_ ) ||
        ( isLineLayoutBusy_() && RealGingiva::canBuildZeroStage( jawPair_, activeJaw_ ) );
}

bool RealGingivaCreatePlugin::activeJawUnbuiltOrChanged_() const
{
    // as step counts it, and changes of this session; gingiva left along older line was asked about then
    return RealGingiva::canBuildZeroStage( jawPair_, activeJaw_ ) &&
        ( RealGingiva::needsZeroStage( jawPair_, activeJaw_ ) || changedJaws_.contains( activeJaw_ ) ||
          isLineLayoutBusy_() );
}

void RealGingivaCreatePlugin::askToBuildLeftJaw_( const JawType nextJaw )
{
    HelpersUI::ModalDialogData dialog = sUnbuiltJawDialog(
        activeJaw_,
        s_tr(
            "It is not built yet, or not along its current cutting line and settings. Build it before going to the "
            "other jaw?" ) );
    dialog.dialogType = HelpersUI::ModalDialogType::YesNoCancel;
    dialog.yesButtonName = _t( "Build" );
    dialog.noButtonName = _t( "Switch without building" );
    dialog.cancelButtonName = _t( "Stay" );
    dialog.okYesCallback = std::bind_front( &RealGingivaCreatePlugin::switchToJaw_, this, nextJaw, true );
    dialog.noCallback = std::bind_front( &RealGingivaCreatePlugin::switchToJaw_, this, nextJaw, false );
    dialog.cancelCallback = std::bind_front( &RealGingivaCreatePlugin::stayOnActiveJaw_, this );
    HelpersUI::ImGuiShowModalDialog( dialog );
}

void RealGingivaCreatePlugin::switchToJaw_( const JawType jawType, const bool buildLeftJaw )
{
    // the answer comes frames after the question, the plugin may be closed or on that jaw by then
    if ( !isActive() || jawType == activeJaw_ )
        return;
    const bool layoutInFlight = isLineLayoutBusy_();
    forgetLineLayouts_();
    // ordered before the new jaw's settings are loaded, which the build takes as they are now
    if ( buildLeftJaw )
        buildZeroStages_( { activeJaw_ }, params_, sShowBuildErrorUnlessCanceled, layoutInFlight );
    else if ( layoutInFlight )
        jawTrimlines_.erase( activeJaw_ ); // the line held is one shown mid-drag, never saved
    activeJaw_ = jawType;
    showJaw_( activeJaw_ );
}

void RealGingivaCreatePlugin::stayOnActiveJaw_()
{
    if ( !isActive() )
        return;
    ActiveJaw::set( activeJaw_ );
    applyJawVisibility_();
}

void RealGingivaCreatePlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::JawTypeSelected )
                onJawSelected_( reinterpret_cast<EventDataJawTypeSelected*>( event.data() )->jawType );
            else if ( event.type() == Event::Type::RealGingivaChanged )
                onRealGingivaChanged_( *static_cast<EventDataRealGingivaChanged*>( event.data() ) );
            else if ( event.type() == Event::Type::GingivaTypeChanged )
                applyJawVisibilityAfterCommand_();
            else if ( event.type() == Event::Type::RealGingivaTrimlineChanged )
                onTrimlineChanged_( static_cast<EventDataRealGingivaTrimlineChanged*>( event.data() )->jawType );
            else if (
                event.type() == Event::Type::TeethMeshChanged || event.type() == Event::Type::TeethCrownChanged ||
                event.type() == Event::Type::TeethStagingChanged )
                trimlineSources_.clear();
        } );
}

void RealGingivaCreatePlugin::onRealGingivaChanged_( const EventDataRealGingivaChanged& changed )
{
    if ( changed.jawType == activeJaw_ && !changed.deformerOnly )
        loadZeroStageParams_( activeJaw_ );
    // an undo can take away the gingiva being shown
    if ( previewing_ && changed.jawType == activeJaw_ && !DataModel::hasZeroStageGingiva( jawPair_, activeJaw_ ) )
        showLine_();
    applyJawVisibilityAfterCommand_();
}

void RealGingivaCreatePlugin::applyJawVisibilityAfterCommand_()
{
    MR::CommandLoop::appendCommand( std::bind_front( &RealGingivaCreatePlugin::applyJawVisibilityIfActive_, this ) );
}

void RealGingivaCreatePlugin::applyJawVisibilityIfActive_()
{
    if ( isActive() )
        applyJawVisibility_();
}

void RealGingivaCreatePlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
    // the last of the closing steps: visibilityOnDisable_ still puts back the gingiva of this pair
    jawPair_.reset();
}

bool RealGingivaCreatePlugin::drawTabs_()
{
    struct SettingsTab
    {
        std::string label;
        bool ( RealGingivaCreatePlugin::*drawContent )();
        bool compact = false;
    };
    std::vector<SettingsTab> tabs{ { s_tr( "Simple" ), &RealGingivaCreatePlugin::drawSimpleContent_ } };
    if ( !previewing_ )
        tabs.push_back( { s_tr( "Cutting line" ), &RealGingivaCreatePlugin::drawLineDetails_ } );
    tabs.push_back( { s_tr( "Black triangles" ), &RealGingivaCreatePlugin::drawBlackTriangleSettings_, true } );
    tabs.push_back( { s_tr( "Fill under the crowns" ), &RealGingivaCreatePlugin::drawUnderToothSettings_, true } );

    std::vector<std::string> tabLabels;
    for ( const SettingsTab& tab : tabs )
        tabLabels.push_back( tab.label );
    if ( !SI::UI::beginTabBar( "##RealGingivaCreateTabs", tabLabels ) )
        return false;
    bool zeroStageChanged = false;
    for ( const SettingsTab& tab : tabs )
    {
        if ( !SI::UI::beginTabItem( tab.label.c_str() ) )
            continue;
        zeroStageChanged |= tab.compact ? drawCompactly_( tab.drawContent ) : ( this->*tab.drawContent )();
        SI::UI::endTabItem();
    }
    SI::UI::endTabBar();
    return zeroStageChanged;
}

bool RealGingivaCreatePlugin::drawSimpleContent_()
{
    if ( !previewing_ )
        drawLineBasics_();

    SI::UI::sectionHeaderInline( _tr( "Gingiva" ) );
    const bool smoothingChanged =
        MR::UI::slider<MR::NoUnit>( _tr( "Smoothing" ), params_.zeroStage.surfaceRelaxIterations, 0, 30 );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "How much the gingiva between the teeth and the cutting line is smoothed when it is built; the margins, "
             "the cutting line and the base stay where they are. 0 keeps the scan as it is." ) );
    const bool marginSmoothingChanged = sDrawMarginSmoothingCombo( params_.zeroStage.marginCorrection );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "How the margin line of each tooth is smoothed on the gingiva before the gaps are filled." ) );
    return smoothingChanged || marginSmoothingChanged;
}

void RealGingivaCreatePlugin::drawLineBasics_()
{
    RealGingiva::InitialTrimlineParams& lineParams = params_.initialTrimline;
    SI::UI::sectionHeaderInline( _tr( "Cutting line" ) );
    followLineSetting_(
        MR::UI::slider<MR::NoUnit>( _tr( "Offset from the teeth, mm" ), lineParams.marginOffset, 0.f, 20.f ) );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "How far from the teeth the cutting line runs, in millimetres: the gingiva kept around the crowns, which "
             "follows the teeth through the treatment." ) );
    followLineSetting_( SI::UI::checkbox( _tr( "Terminal tooth" ), &lineParams.terminalTooth ) );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Pull the line to the last tooth of each side and close it behind that tooth by a spline instead of "
             "following the scan, which is mostly noise there." ) );
    // 0 spreads the points evenly and is set on the Cutting line tab only
    if ( lineParams.keyPointsPerTooth == 0 )
        return;
    bool pointsBetweenTeeth = lineParams.keyPointsPerTooth == 2;
    const bool pointsBetweenTeethChanged = SI::UI::checkbox( _tr( "Points between teeth" ), &pointsBetweenTeeth );
    lineParams.keyPointsPerTooth = pointsBetweenTeeth ? 2 : 1;
    followLineSetting_( pointsBetweenTeethChanged );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Put points of the line across the contacts of neighbouring teeth too; off, the line has points only "
             "across the middle of each tooth." ) );
}

bool RealGingivaCreatePlugin::drawLineDetails_()
{
    RealGingiva::InitialTrimlineParams& lineParams = params_.initialTrimline;
    if ( lineParams.terminalTooth )
    {
        followLineSetting_(
            MR::UI::slider<MR::NoUnit>(
                _tr( "Offset from the last tooth, mm" ), lineParams.terminalToothOffset, 0.f,
                lineParams.marginOffset ) );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "How far from the last tooth of each side the line runs, in millimetres; 0 puts it on the margin." ) );
        followLineSetting_(
            MR::UI::slider<MR::NoUnit>( _tr( "Transition, teeth" ), lineParams.terminalTransitionTeeth, 0, 4 ) );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Over how many teeth the offset comes down from the margin offset to the terminal tooth offset." ) );
        followLineSetting_(
            MR::UI::slider<MR::NoUnit>( _tr( "Cap end clearance, mm" ), lineParams.capEndCut, 0.f, 5.f ) );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "How much is cut off either end of the line round the back of the terminal tooth, and how far the "
                 "points of the scan keep from the cut ends, so the line passes into it without a kink. 0 keeps the "
                 "whole line round the tooth." ) );
    }
    followLineSetting_( MR::UI::slider<MR::NoUnit>( _tr( "Points per tooth" ), lineParams.keyPointsPerTooth, 0, 2 ) );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Points of the automatic line on each side of a tooth: 1 across its middle, 2 also across its contacts "
             "with the next tooth, so the points keep to the teeth as the line moves. 0 spreads them evenly along "
             "the line." ) );
    if ( lineParams.keyPointsPerTooth == 0 )
    {
        followLineSetting_(
            MR::UI::slider<MR::NoUnit>(
                _tr( "Points on the line" ), lineParams.controllersAmount, size_t( 12 ), size_t( 120 ) ) );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "How many points the automatic line is drawn with." ) );
    }
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        followLineSetting_(
            MR::UI::slider<MR::NoUnit>( _tr( "Turn filter, deg" ), lineParams.minTurnAngleDeg, 0.f, 120.f ) );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Key points the line turns sharper than this are dropped, which is what removes its loops." ) );
    }
    return false;
}

bool RealGingivaCreatePlugin::drawCompactly_( bool ( RealGingivaCreatePlugin::*drawContent )() )
{
    const ImGuiStyle& style = ImGui::GetStyle();
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2( style.ItemSpacing.x, 0.5f * style.ItemSpacing.y ) );
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2( style.FramePadding.x, 0.6f * style.FramePadding.y ) );
    const bool changed = ( this->*drawContent )();
    ImGui::PopStyleVar( 2 );
    return changed;
}

bool RealGingivaCreatePlugin::drawBlackTriangleSettings_()
{
    RealGingiva::ScanCleanupParams& cleanup = params_.zeroStage.cleanup;
    RealGingiva::SpikeRemovalParams& spikes = params_.zeroStage.spikes;
    RealGingiva::BridgeParams& bridges = params_.zeroStage.bridges;
    const float rightHalfX = sRightHalfOfRow();
    const bool developerMode = DeveloperModePlugin::isDeveloperModeEnabled();
    bool changed = false;

    SI::UI::sectionHeaderInline( _tr( "Scan" ) );
    changed |= SI::UI::checkbox( _tr( "Clean the scan" ), &cleanup.enabled );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Where two crowns touch the scan between them is full of spikes and self-intersections: drop them before "
             "the holes under the crowns are filled." ) );
    if ( cleanup.enabled )
    {
        if ( developerMode )
        {
            ImGui::SameLine( rightHalfX );
            changed |= SI::UI::checkbox( _tr( "Remove self-intersections" ), &cleanup.removeSelfIntersections );
        }
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Radius, mm" ), cleanup.radius, 0.3f, 4.f );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "How far around the place where two crowns touch the scan is cleaned, in millimetres." ) );
        if ( developerMode )
        {
            changed |= MR::UI::slider<MR::NoUnit>( _tr( "Shrink and expand, hops" ), cleanup.openingHops, 0, 6 );
            ImGuiHelpers::setEnabledTooltipIfHovered(
                _tr( "Spikes, threads and strips of the scan thinner than this many triangles are dropped." ) );
        }
    }
    changed |= MR::UI::slider<MR::NoUnit>( _tr( "Trim width, mm" ), cleanup.papillaTrimWidth, 0.f, 1.f );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "The scan narrower than this between the rings of two crowns is cut off: the needle a papilla tapers to "
             "between crowns that touch. 0 trims nothing." ) );

    SI::UI::sectionHeaderInline( _tr( "Spikes" ) );
    changed |= SI::UI::checkbox( _tr( "Remove spikes" ), &spikes.enabled );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Relax the tips of the spikes the scanner leaves, before the holes under the crowns are filled." ) );
    if ( spikes.enabled )
    {
        ImGui::SameLine( rightHalfX );
        changed |= SI::UI::checkbox( _tr( "Over the whole scan" ), &spikes.everywhere );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Off: only within the black triangle radius, where spikes gather. On: everywhere on the scan." ) );
    }
    if ( spikes.enabled && developerMode )
    {
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Spike angle, deg" ), spikes.minSumAngleDeg, 30.f, 340.f );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "A vertex whose triangles' angles add up to less than this is a spike tip. A flat surface adds up "
                 "to 360; the smaller the value, the sharper a spike has to be to be relaxed." ) );
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Iterations" ), spikes.iterations, 1, 50 );
    }

    SI::UI::sectionHeaderInline( _tr( "Bridges" ) );
    changed |= SI::UI::checkbox( _tr( "Bridge between crowns" ), &bridges.enabled );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr(
        "Split the hole two touching crowns share by a bridge across the black triangle, so that the gingiva under "
        "each crown is filled on its own. Crowns with space between them need none." ) );
    if ( bridges.enabled )
    {
        ImGui::SameLine( rightHalfX );
        changed |= SI::UI::checkbox( _tr( "Junctions of three" ), &bridges.junctions );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Where three crowns touch, one of them out of the arch, split the hole they share by two bridges from "
                 "the papilla between the outer two, so that it parts into two papillae as the tooth comes into "
                 "line." ) );
        changed |= SI::UI::checkbox( _tr( "Saddles" ), &bridges.saddles );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Hang each bridge as a saddle in the middle between the two teeth, low enough to keep clear of both, "
                 "instead of a straight line between the papilla tips." ) );
    }
    if ( bridges.enabled && bridges.saddles )
    {
        changed |=
            MR::UI::slider<MR::NoUnit>( _tr( "Saddle off the teeth, mm" ), bridges.saddle.crownClearance, 0.f, 1.f );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "How far the middle of a saddle keeps from both teeth." ) );
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Least sag, mm" ), bridges.saddle.minSag, 0.f, 1.f );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "How far the middle of a saddle hangs below the line between the papilla tips at the least." ) );
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Most sag, mm" ), bridges.saddle.maxSag, 0.5f, 4.f );
    }
    return changed;
}

bool RealGingivaCreatePlugin::drawUnderToothSettings_()
{
    RealGingiva::UnderToothParams& underTooth = params_.zeroStage.underTooth;
    const bool developerMode = DeveloperModePlugin::isDeveloperModeEnabled();
    bool changed = false;
    if ( developerMode )
    {
        changed |= SI::UI::comboByEnum(
            ( s_tr( "Triangulation" ) + "##RealGingivaCreate" ).c_str(), &underTooth.fillMetric, true,
            fillMetricNames_ );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "How the hole under a crown is triangulated before it is split. The ones that weigh the angle "
                 "between neighbouring faces avoid sharp folds." ) );
    }
    changed |= SI::UI::comboByEnum(
        ( s_tr( "Shape" ) + "##RealGingivaCreate" ).c_str(), &underTooth.smoothing, true, underToothSmoothingNames_ );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Membrane: pulled tight over the hole, then relaxed. Curvature: carries the curvature of the surface "
             "around on into the hole, then relaxed. Relax only: as split, only relaxed." ) );
    if ( developerMode )
    {
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Edge length, mm" ), underTooth.maxEdgeLen, 0.f, 2.f );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "The fill is split until no edge is longer. 0 leaves it as triangulated." ) );
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Relax iterations" ), underTooth.relaxIterations, 0, 50 );
    }
    MR::UI::transparentTextWrapped( _tr( "Applied when the gingiva is built" ) );
    return changed;
}

void RealGingivaCreatePlugin::requestLineLayout_( const bool saveAsStep )
{
    saveLaidOutLine_ |= saveAsStep;
    lineLayoutPending_ = true;
    if ( !lineLayoutRunning_ )
        startLineLayout_();
}

void RealGingivaCreatePlugin::startLineLayout_()
{
    lineLayoutPending_ = false;
    auto sources = trimlineSourcesOf_( activeJaw_ );
    if ( !sources )
    {
        onLineLaidOut_(
            activeJaw_,
            MR::unexpected( fmt::format( "The {} jaw has no scans to lay the line on", toString( activeJaw_ ) ) ),
            false );
        return;
    }
    lineLayoutRunning_ = true;
    lineLayoutTasks_.run(
        [this, jawType = activeJaw_, sources = std::move( sources ), lineParams = params_.initialTrimline,
         generation = lineLayoutGeneration_]
        {
            auto trimline = std::make_shared<MR::Expected<RealGingiva::InitialTrimline>>(
                RealGingiva::buildInitialTrimline( *sources, lineParams ) );
            MR::CommandLoop::appendCommand(
                [this, jawType, generation, sources, trimline]
                { onLineLaidOutLive_( jawType, generation, *sources, std::move( *trimline ) ); } );
        } );
}

void RealGingivaCreatePlugin::onLineLaidOutLive_(
    const JawType jawType, const uint64_t generation, const RealGingiva::TrimlineSources& sources,
    MR::Expected<RealGingiva::InitialTrimline> trimline )
{
    lineLayoutRunning_ = false;
    const bool laidOnCurrentScans = isActive() && sTakenFromCurrentScans( sources, jawPair_, jawType );
    if ( generation == lineLayoutGeneration_ && !laidOnCurrentScans )
    {
        Logs::warn( "Real gingiva: the scans of the {} jaw changed while its line was laid out", toString( jawType ) );
        lineLayoutPending_ = true;
    }
    else if ( generation == lineLayoutGeneration_ )
    {
        // a result is shown while the control is still dragged, and saved only once it is the last one
        const bool isLast = !lineLayoutPending_;
        markChanged_( jawType );
        onLineLaidOut_( jawType, std::move( trimline ), isLast && std::exchange( saveLaidOutLine_, false ) );
    }
    if ( lineLayoutPending_ )
        startLineLayout_();
}

void RealGingivaCreatePlugin::forgetLineLayouts_()
{
    ++lineLayoutGeneration_;
    lineLayoutPending_ = false;
    saveLaidOutLine_ = false;
}

void RealGingivaCreatePlugin::followLineSetting_( const bool changed )
{
    const bool released = ImGui::IsItemDeactivatedAfterEdit();
    if ( changed || released )
        requestLineLayout_( released || !ImGui::IsItemActive() );
}

std::shared_ptr<const RealGingiva::TrimlineSources> RealGingivaCreatePlugin::trimlineSourcesOf_( const JawType jawType )
{
    if ( const auto cachedIt = trimlineSources_.find( jawType ); cachedIt != trimlineSources_.end() )
    {
        if ( sTakenFromCurrentScans( *cachedIt->second, jawPair_, jawType ) )
            return cachedIt->second;
        trimlineSources_.erase( cachedIt );
    }
    auto sources = RealGingiva::collectTrimlineSources( jawPair_, jawType );
    if ( !sources )
    {
        Logs::error( "Real gingiva of the {} jaw: {}", toString( jawType ), sources.error() );
        return nullptr;
    }
    auto sharedSources = std::make_shared<const RealGingiva::TrimlineSources>( std::move( *sources ) );
    trimlineSources_.emplace( jawType, sharedSources );
    return sharedSources;
}

std::string RealGingivaCreatePlugin::buildDisableReason_() const
{
    if ( isLineLayoutBusy_() )
        return s_tr( "The cutting line is being laid out" );
    const bool lineMissing = RealGingiva::canBuildZeroStage( jawPair_, activeJaw_ ) && !hasCuttingLine_( activeJaw_ ) &&
        !DataModel::getRealGingivaTrimline( jawPair_, activeJaw_ );
    return lineMissing ? s_tr( "The cutting line is not laid out yet" ) : std::string{};
}

bool RealGingivaCreatePlugin::hasCuttingLine_( const JawType jawType ) const
{
    const auto trimlineIt = jawTrimlines_.find( jawType );
    return trimlineIt != jawTrimlines_.end() && trimlineIt->second.keyVerts.size() >= 3;
}

void RealGingivaCreatePlugin::buildZeroStages_(
    const std::vector<JawType>& jawTypes, const ConfigParams& params,
    std::function<void( const MR::Expected<void>& )> onApplied, const bool layOutLinesAnew )
{
    // held until the result is applied, so Fast Forward waits for the build
    auto progressHolder = startProgressHolding_();
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        s_tr( "Build the real gingiva" ).c_str(),
        [this, jawPair = jawPair_, jawTypes,
         editedTrimlines = layOutLinesAnew ? std::map<JawType, RealGingiva::InitialTrimline>{} : jawTrimlines_,
         savedTrimlines = layOutLinesAnew ? std::map<JawType, DataModel::RealGingivaTrimline>{}
                                          : RealGingiva::collectSavedTrimlines( jawPair_, jawTypes ),
         lineParams = params.initialTrimline, zeroStageParams = params.zeroStage, progressHolder,
         onApplied = std::move( onApplied )]() -> std::function<void()>
        {
            auto builtJaws = std::make_shared<std::vector<RealGingiva::BuiltJaw>>( RealGingiva::buildZeroStages(
                jawPair, jawTypes, editedTrimlines, savedTrimlines, lineParams, zeroStageParams,
                MR::ProgressBar::callBackSetProgress ) );
            return [this, jawPair, builtJaws, progressHolder, onApplied]()
            {
                onApplied( applyZeroStages_( jawPair, *builtJaws ) );
            };
        } );
}

MR::Expected<void> RealGingivaCreatePlugin::applyZeroStages_(
    const std::shared_ptr<DataModel::JawPair>& jawPair, std::vector<RealGingiva::BuiltJaw>& builtJaws )
{
    if ( jawPair != jawPair_ )
    {
        Logs::warn(
            "Real gingiva: the plugin closed or the case changed while the gingiva was built, nothing applied" );
        return MR::unexpected( s_tr( "The case changed while its gingiva was built" ) );
    }
    MR::ScopeHistory historyScope( _t( "Build the real gingiva" ) );
    std::string errors;
    bool canceled = false;
    for ( RealGingiva::BuiltJaw& builtJaw : builtJaws )
    {
        if ( !builtJaw.geometry && builtJaw.geometry.error() == MR::stringOperationCanceled() )
        {
            Logs::info( "Real gingiva of the {} jaw: the build was canceled", toString( builtJaw.jawType ) );
            canceled = true;
            continue;
        }
        if ( !builtJaw.geometry )
        {
            Logs::error( "Real gingiva of the {} jaw: {}", toString( builtJaw.jawType ), builtJaw.geometry.error() );
            errors += sBuildFailureText( builtJaw.jawType ) + "\n";
            continue;
        }
        const auto realGingiva = DataModel::makeRealGingiva(
            std::move( *builtJaw.geometry ),
            RealGingiva::chooseDeformerType( jawPair_, builtJaw.jawType, params_.deformation.deformer ),
            RealGingiva::loadDeformerParams() );
        if ( !putIntoCase_( builtJaw.jawType, realGingiva ) )
        {
            errors += sBuildFailureText( builtJaw.jawType ) + "\n";
            continue;
        }
        Logs::info( "Real gingiva of the {} jaw built", toString( builtJaw.jawType ) );
        changedJaws_.erase( builtJaw.jawType );
        saveLine_( builtJaw.jawType, builtJaw.trimline, _t( "Build the real gingiva" ) );
    }

    if ( !errors.empty() )
        return MR::unexpected( std::move( errors ) );
    if ( canceled )
        return MR::unexpectedOperationCanceled();
    return {};
}

bool RealGingivaCreatePlugin::putIntoCase_(
    const JawType jawType, const std::shared_ptr<DataModel::RealGingiva>& realGingiva )
{
    const std::string historyName = _t( "Build the real gingiva" );
    MR::AppendHistory<SI::HistoryActions::RealGingivaReplaced>( historyName, jawPair_, jawType );
    if ( !DataModel::addRealGingiva( jawPair_, jawType, realGingiva ) )
    {
        // the old real gingiva is gone already, so the jaw goes back to the fake one
        Logs::error( "Real gingiva of the {} jaw: the jaw did not take it", toString( jawType ) );
        SI::HistoryActions::setJawGingivaTypeWithHistory(
            jawPair_, jawType, DataModel::GingivaType::FakeGingiva, historyName );
        return false;
    }
    SI::HistoryActions::setJawGingivaTypeWithHistory(
        jawPair_, jawType, DataModel::GingivaType::RealGingiva, historyName );
    return true;
}

bool RealGingivaCreatePlugin::needsBuild_( const JawType jawType ) const
{
    // dialog builds also jaw whose gingiva is not along its line or settings; step builds only jaw with none
    return RealGingiva::canBuildZeroStage( jawPair_, jawType ) &&
        ( RealGingiva::needsZeroStage( jawPair_, jawType ) ||
          RealGingiva::isBuiltAlongAnotherLine( jawPair_, jawType ) || changedJaws_.contains( jawType ) );
}

void RealGingivaCreatePlugin::applyActiveJaw_()
{
    if ( needsBuild_( activeJaw_ ) )
    {
        buildZeroStages_(
            { activeJaw_ }, params_, std::bind_front( &RealGingivaCreatePlugin::onAppliedByUser_, this, activeJaw_ ) );
    }
    else if ( DataModel::hasZeroStageGingiva( jawPair_, activeJaw_ ) )
    {
        showPreview_();
    }
    else
    {
        Logs::warn( "Real gingiva: the {} jaw has no gingiva scan to build the gingiva from", toString( activeJaw_ ) );
        sShowBuildError( s_tr( "This jaw has no gingiva scan to build the gingiva from" ) );
    }
}

void RealGingivaCreatePlugin::onAppliedByUser_( const JawType jawType, const MR::Expected<void>& applied )
{
    if ( !applied )
        sShowBuildErrorUnlessCanceled( applied );
    else if ( isActive() && jawType == activeJaw_ )
        showPreview_();
}

void RealGingivaCreatePlugin::markChanged_( const JawType jawType )
{
    changedJaws_.insert( jawType );
    // changed again after Next went on without building it: Next asks anew
    jawsPassedByNext_.erase( jawType );
}

void RealGingivaCreatePlugin::onZeroStageSettingChanged_()
{
    markChanged_( activeJaw_ );
    rebuildPreviewOnRelease_ = previewing_;
}

bool RealGingivaCreatePlugin::nextBuilds_( const JawType jawType ) const
{
    return needsBuild_( jawType ) && !jawsPassedByNext_.contains( jawType );
}

JawType RealGingivaCreatePlugin::nextJawToBuild_() const
{
    const std::vector<JawType> jawTypes = DataModel::getActiveJawTypes();
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( std::ranges::find( jawTypes, jawType ) != jawTypes.end() && nextBuilds_( jawType ) )
            return jawType;
    }
    return JawType::Unknown;
}

void RealGingivaCreatePlugin::passActiveJaw_()
{
    // jaw still being built would be built second time
    if ( isInProgress() )
        return;
    const JawType passedJaw = activeJaw_;
    if ( !nextBuilds_( passedJaw ) )
    {
        goOnFromPassedJaw_();
        return;
    }
    if ( !buildDisableReason_().empty() )
    {
        Logs::warn(
            "Real gingiva: Next did not build the {} jaw, its cutting line is not ready", toString( activeJaw_ ) );
        return;
    }
    // first build goes without asking; jaw built and changed here is asked about
    if ( DataModel::hasZeroStageGingiva( jawPair_, passedJaw ) )
        askToBuildPassedJaw_( passedJaw );
    else
        buildPassedJaw_( passedJaw );
}

void RealGingivaCreatePlugin::askToBuildPassedJaw_( const JawType jawType )
{
    HelpersUI::ModalDialogData dialog = sUnbuiltJawDialog(
        jawType,
        s_tr( "It is not built yet, or not along its current cutting line and settings. Build it before going on?" ) );
    dialog.dialogType = HelpersUI::ModalDialogType::YesNoCancel;
    dialog.yesButtonName = _t( "Build" );
    dialog.noButtonName = _t( "Go on without building" );
    dialog.cancelButtonName = _t( "Stay" );
    dialog.okYesCallback = std::bind_front( &RealGingivaCreatePlugin::buildPassedJaw_, this, jawType );
    dialog.noCallback = std::bind_front( &RealGingivaCreatePlugin::passWithoutBuild_, this, jawType );
    HelpersUI::ImGuiShowModalDialog( dialog );
}

void RealGingivaCreatePlugin::passWithoutBuild_( const JawType jawType )
{
    // answer comes frames after question, plugin may be closed or on other jaw by then
    if ( !isActive() || jawType != activeJaw_ )
        return;
    Logs::info( "Real gingiva: Next went on from the {} jaw without building it", toString( jawType ) );
    jawsPassedByNext_.insert( jawType );
    goOnFromPassedJaw_();
}

void RealGingivaCreatePlugin::buildPassedJaw_( const JawType jawType )
{
    // answer comes frames after question, plugin may be closed or on other jaw by then
    if ( !isActive() || jawType != activeJaw_ )
        return;
    buildZeroStages_(
        { jawType }, params_, std::bind_front( &RealGingivaCreatePlugin::onJawBuiltForNext_, this, jawType ) );
}

void RealGingivaCreatePlugin::buildForRun_()
{
    // jaws still being built would be built second time
    if ( isInProgress() )
        return;
    const std::vector<JawType> jawTypes = RealGingiva::jawsNeedingZeroStage( jawPair_ );
    if ( jawTypes.empty() )
    {
        Logs::warn( "Real gingiva: the run found no jaw that needs its real gingiva built" );
        return;
    }
    // run builds jaws with no gingiva, by config as console does, not by settings dialog shows for one jaw
    buildZeroStages_( jawTypes, configParams_, std::bind_front( &RealGingivaCreatePlugin::onBuiltForRun_, this ) );
}

void RealGingivaCreatePlugin::onBuiltForRun_( const MR::Expected<void>& applied )
{
    if ( applied )
    {
        if ( !isActive() )
            return;
        // run built by config: dialog shows settings gingiva is built with, not ones edited before run
        loadZeroStageParams_( activeJaw_ );
        // dialog stays open when run lands in non-blocking step: it shows result, as after Next
        if ( configParams_.reviewResultOnNext )
            showResultForReview_();
        return;
    }
    // run that is told nothing asks step again, and builds same jaws anew
    if ( applied.error() == MR::stringOperationCanceled() )
        cancelProgress_();
    else
        failProgress_( applied.error() );
}

void RealGingivaCreatePlugin::onJawBuiltForNext_( const JawType jawType, const MR::Expected<void>& applied )
{
    if ( applied )
    {
        goOnFromPassedJaw_();
        return;
    }
    // Next by hand is no run: failure is shown, not left on step for next run to take as its own
    Logs::warn( "Real gingiva: Next left the {} jaw not built", toString( jawType ) );
    sShowBuildErrorUnlessCanceled( applied );
}

void RealGingivaCreatePlugin::goOnFromPassedJaw_()
{
    if ( !isActive() )
        return;
    const JawType nextJaw = nextJawToBuild_();
    if ( nextJaw != JawType::Unknown )
    {
        if ( !ActiveJaw::set( nextJaw ) )
            goToJaw_( nextJaw );
    }
    else if ( configParams_.reviewResultOnNext )
    {
        showResultForReview_();
    }
    else
    {
        const auto workflow = WorkflowPlugin::instance();
        if ( workflow && !workflow->action() )
            Logs::warn(
                "Real gingiva: every jaw is built, but the workflow cannot go on: {}", workflow->isAvailable( {} ) );
    }
}

void RealGingivaCreatePlugin::showResultForReview_()
{
    if ( !DataModel::hasZeroStageGingiva( jawPair_, activeJaw_ ) )
    {
        Logs::warn( "Real gingiva: no jaw to build, but the {} jaw has no gingiva to show", toString( activeJaw_ ) );
        return;
    }
    showPreview_();
    // choice of both jaws comes back as JawTypeSelected, which shows them; made on open, it comes before plugin listens
    const bool hasTwoJaws = DataModel::getActiveJawTypes().size() > 1;
    if ( hasTwoJaws )
    {
        ActiveJaw::set( ActiveJaw::Choice::Both );
        // set tells whether choice changed, not what it became: other single-jaw plugin narrows both to one
        if ( ActiveJaw::isChosen( JawType::Upper ) && ActiveJaw::isChosen( JawType::Lower ) )
            showBothJaws_();
    }
    if ( hasTwoJaws && !bothJawsShown_ )
    {
        // not offered again, or Next would never leave step
        reviewSkipped_ = true;
        Logs::warn(
            "Real gingiva: both jaws could not be chosen to show the result, the {} jaw shown",
            toString( activeJaw_ ) );
    }
    else
        Logs::info( "Real gingiva: every jaw is built, the result is shown before the step is left" );
}

std::vector<JawType> RealGingivaCreatePlugin::jawsToReset_() const
{
    if ( !bothJawsShown_ )
        return RealGingiva::canBuildZeroStage( jawPair_, activeJaw_ ) ? std::vector<JawType>{ activeJaw_ }
                                                                      : std::vector<JawType>{};
    std::vector<JawType> jawTypes;
    for ( const JawType jawType : DataModel::getActiveJawTypes() )
        if ( RealGingiva::canBuildZeroStage( jawPair_, jawType ) )
            jawTypes.push_back( jawType );
    return jawTypes;
}

void RealGingivaCreatePlugin::onResetPressed_()
{
    const std::vector<JawType> jawTypes = jawsToReset_();
    if ( jawTypes.empty() )
        return;
    forgetLineLayouts_();
    keyPointsEditor_.stop();
    // so the signals of the changes below find no line held and no gingiva shown, and lay out no line of their own
    for ( const JawType jawType : jawTypes )
        jawTrimlines_.erase( jawType );
    previewing_ = false;
    {
        const std::string historyName = _t( "Reset the real gingiva" );
        MR::ScopeHistory historyScope( historyName );
        for ( const JawType jawType : jawTypes )
        {
            removeRealGingivaWithHistory_( jawType, historyName );
            setSavedLine_( jawType, std::nullopt, historyName );
        }
    }
    for ( const JawType jawType : jawTypes )
    {
        changedJaws_.erase( jawType );
        jawsPassedByNext_.erase( jawType );
        Logs::info( "Real gingiva of the {} jaw reset", toString( jawType ) );
    }
    // after both jaws the plugin starts over as it opens; set before the choice of both is narrowed to it
    const JawType firstJaw = nextJawToBuild_();
    activeJaw_ = jawTypes.size() > 1 && firstJaw != JawType::Unknown ? firstJaw : jawTypes.front();
    loadJawParams_( activeJaw_ );
    showLine_();
}

void RealGingivaCreatePlugin::removeRealGingivaWithHistory_( const JawType jawType, const std::string& historyName )
{
    if ( !DataModel::getRealGingiva( jawPair_, jawType ) )
        return;
    SI::HistoryActions::setJawGingivaTypeWithHistory(
        jawPair_, jawType, DataModel::GingivaType::FakeGingiva, historyName );
    MR::AppendHistory<SI::HistoryActions::RealGingivaReplaced>( historyName, jawPair_, jawType );
    DataModel::removeRealGingiva( jawPair_, jawType );
}

RealGingivaCreatePlugin::Work RealGingivaCreatePlugin::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !isAvailable() )
        return {};
    // Next of open dialog: what needs building, then both jaws shown, then leaving; run and closed dialog ask step
    if ( !isActive() || isFastForwardInProgress() )
    {
        const auto step = sStep();
        return step ? step->hasWork( jawPair ) : Work{};
    }
    const bool toReview = configParams_.reviewResultOnNext && DataModel::getActiveJawTypes().size() > 1 &&
        !bothJawsShown_ && !reviewSkipped_ && DataModel::hasZeroStageGingiva( jawPair_, activeJaw_ );
    if ( nextJawToBuild_() == JawType::Unknown && !toReview )
        return {};
    Work work;
    work.hasWork = true;
    // jaw still being built would be built second time; Next building active jaw with no line would do nothing
    if ( isInProgress() )
        work.workDefinition = s_tr( "The real gingiva is being built" );
    else if ( nextBuilds_( activeJaw_ ) )
        work.workDefinition = buildDisableReason_();
    if ( !work.workDefinition.empty() )
        return work;
    work.callback = std::bind_front( &RealGingivaCreatePlugin::passActiveJaw_, this );
    work.callbackDefinition = "Build what needs it, then show both jaws.";
    work.stayInPluginAfterWorkFinished = true;
    return work;
}

bool RealGingivaCreatePlugin::shouldRunModalDialog_()
{
    if ( SmileBasePlugin::shouldRunModalDialog_() )
        return true;
    // run has nobody to ask; Next builds what needs it before leaving, so this is closing
    // Next already told to go on without building it asks no more
    if ( isFastForwardInProgress() || leaveWithoutBuild_ || jawsPassedByNext_.contains( activeJaw_ ) ||
         !activeJawUnbuiltOrChanged_() )
        return false;

    modalDialogData_ = sUnbuiltJawDialog(
        activeJaw_,
        s_tr( "It is not built yet, or not along its current cutting line and settings. Leave without building it?" ) );
    modalDialogData_.dialogType = HelpersUI::ModalDialogType::YesNo;
    // closing asks again after answer: this time it closes
    modalDialogData_.okYesCallback = [this]()
    {
        leaveWithoutBuild_ = true;
    };
    modalDialogData_.yesButtonName = s_tr( "Leave without building" );
    modalDialogData_.noButtonName = s_tr( "Stay" );
    return true;
}

void RealGingivaCreatePlugin::drawButtons_()
{
    const int buttonCount = previewing_ ? 2 : 3;
    const MR::Vector2f buttonSize{ ImGuiHelpers::calcItemWidth( buttonCount ), style_->buttonHeight() };
    if ( !previewing_ )
    {
        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, ( s_tr( "Rebuild Line" ) + "##RealGingivaCreate" ).c_str(), buttonSize,
                 s_tr( "Lay the automatic cutting line out again with these settings" ).c_str() ) )
        {
            requestLineLayout_( true );
        }
        ImGui::SameLine();
    }

    std::string resetDisableReason;
    if ( jawsToReset_().empty() )
        resetDisableReason = s_tr( "This jaw has no gingiva scan to build the gingiva from" );
    if ( SI::UI::button(
             SI::UI::ButtonType::Standard, ( s_tr( "Reset" ) + "##RealGingivaCreate" ).c_str(), buttonSize,
             bothJawsShown_ ? s_tr(
                                  "Remove the real gingiva of both jaws, their zero stages included, and lay "
                                  "the automatic cutting lines out again with the default settings" )
                                  .c_str()
                            : s_tr(
                                  "Remove the real gingiva of this jaw, its zero stage included, and lay the "
                                  "automatic cutting line out again with the default settings" )
                                  .c_str(),
             resetDisableReason.c_str() ) )
    {
        onResetPressed_();
    }
    ImGui::SameLine();

    const std::string applyDisableReason = buildDisableReason_();
    if ( SI::UI::button(
             SI::UI::ButtonType::Main, ( s_tr( "Apply" ) + "##RealGingivaCreate" ).c_str(), buttonSize,
             s_tr( "Build the gingiva of this jaw along its cutting line and show it" ).c_str(),
             applyDisableReason.c_str() ) )
    {
        applyActiveJaw_();
    }
}

void RealGingivaCreatePlugin::drawViewSwitcher_()
{
    int viewIndex = previewing_ ? 1 : 0;
    if ( !SI::UI::modeSwitcher(
             "##RealGingivaCreateView", { s_tr( "Cutting line" ), s_tr( "Gingiva" ) }, viewIndex,
             { 0.f, SI::UI::getSegmentedSwitcherHeightUnscaled() }, { std::string{}, buildDisableReason_() },
             { s_tr( "Edit where the scan is cut" ), s_tr( "Build the gingiva along the line and show it" ) } ) )
        return;
    if ( viewIndex == 1 )
        applyActiveJaw_();
    else
        showLine_();
}

void RealGingivaCreatePlugin::drawDialogContent_( ImGuiContext* )
{
    drawActiveJawHeader_();
    if ( bothJawsShown_ )
        MR::UI::transparentTextWrapped( _tr( "Choose one jaw to change its settings" ) );
    ImGui::BeginDisabled( bothJawsShown_ );
    GingivaModelSwitch::draw( jawPair_, "##RealGingivaCreate" );
    ImGui::EndDisabled();
    drawViewSwitcher_();
    ImGui::BeginDisabled( bothJawsShown_ );
    if ( isFullInterface_() ? drawTabs_() : drawSimpleContent_() )
        onZeroStageSettingChanged_();
    ImGui::EndDisabled();
    if ( rebuildPreviewOnRelease_ && !ImGui::IsAnyItemActive() )
    {
        rebuildPreviewOnRelease_ = false;
        applyActiveJaw_();
    }
    if ( !previewing_ )
        drawEditingHints_();
    drawButtons_();
}

void RealGingivaCreatePlugin::drawEditingHints_()
{
    MR::UI::transparentTextWrapped( _tr( "Move the points to change where the scan is cut" ) );
    MR::UI::transparentTextWrapped( _tr( "Hold A and click on the scan to add a point" ) );
    const std::string deletePointText =
        fmt::format( f_tr( "Click {} + LMB to delete a point" ), PlatformUI::getAltButtonName() );
    MR::UI::transparentTextWrapped( "%s", deletePointText.c_str() );
}

MR_REGISTER_RIBBON_ITEM( RealGingivaCreatePlugin )
