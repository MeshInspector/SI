#include "PlaceAttachmentsPlugin.h"

#include "AttachmentCollisionsPlugin.h"
#include "AttachmentProblemsHighlight.h"
#include "DeveloperModePlugin.h"
#include "ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "Gui2D.h"
#include "HistoryActions.h"
#include "PluginsManager.h"
#include "SharedTextures.h"
#include "ShortcutsUtils.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "StageRangeWidget.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"

#include "SmileInspectorBasicUtils/AttachmentsProblemsColoring.h"
#include "SmileInspectorBasicUtils/DefaultAppearance.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/AttachmentPresetsText.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/LibrariesAttachmentsManager.h"
#include "DataModelUtils/Workflow/WorkflowStepAttachments.h"

#include "DentalGeometry/AttachmentPlacement.h"

#include "DataModel/Attachment.h"
#include "DataModel/AttachmentPresets.h"
#include "DataModel/AttachmentShape.h"
#include "DataModel/AttachmentsLibrary.h"
#include "DataModel/TeethTransforms.h"
#include "DataModel/ToothStagesUtils.h"

#include "Utils/execute.h"
#include "Utils/LastFolderHelper.h"

#include "MRMesh/MRChangeSceneAction.h"
#include "MRMesh/MRChangeXfAction.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonRegisterItem.h"
#include "MRViewer/MRUITestEngine.h"

#include <json/writer.h>

#include <fstream>

namespace
{

PlaceAttachmentsPlugin* sInstance{ nullptr };

constexpr const char* cLastFolderHintKey = "LastAttachmentLibAdded";

// The same command name as in registerDefaultShortcutCommands() and in personal.Shortcuts
constexpr char cShowCorrectedAttachmentsShortcut[] = "ShowCorrectedAttachments";

// the least depth of a snap the sliders offer, in percent of the attachment's volume: no depth at all leaves the
// pressing no step to make. The most is the configuration's, maxVolumeDiveInQuotient
constexpr float cSnapDepthMinPercent = 1.f;

// The deepest share of its volume a snap may be asked to leave in the tooth: the configuration's, kept between the
// least depth and the whole attachment - whatever the key holds, the sliders get a range that is one
float sSnapDepthLimit( const SnappingSettings& settings )
{
    return std::clamp( settings.maxVolumeDiveInQuotient, cSnapDepthMinPercent / 100.f, 1.f );
}

static DataModel::Attachment::VolumeModificationType sRestrictModType(
    DataModel::Attachment::VolumeModificationType type )
{
    if ( type == DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION )
    {
        return DataModel::Attachment::VolumeModificationType::VOLUME_ADD;
    }

    return type;
}

ToothID sAttachmentToothId( const DataModel::Attachment& attachment )
{
    if ( const auto tooth = dynamic_cast<const DataModel::Tooth*>( attachment.parent() ) )
        return tooth->getToothID();

    return {};
}

JawType sAttachmentJawType( const DataModel::Attachment& attachment )
{
    return sAttachmentToothId( attachment ).jawType();
}

// Never taller than a text line, so that the button does not stretch the table row it is drawn in.
float sCopyButtonSize()
{
    return std::min( 16.f * MR::UI::scale(), ImGui::GetTextLineHeight() );
}

void sTableCellTextColored( const ImVec4& color, const std::string& text, const std::string& tooltip )
{
    ImGui::TextColored( color, "%s", text.c_str() );
    ImGuiHelpers::setEnabledTooltipIfHovered( tooltip.c_str() );
}

bool sProblemInvolves(
    const AttachmentsCorrectness::Problem& problem, const std::shared_ptr<DataModel::Attachment>& attachment )
{
    return problem.attachment.lock() == attachment || problem.otherAttachment.lock() == attachment;
}

bool sAnyProblemInvolves(
    const std::vector<AttachmentsCorrectness::Problem>& problems,
    const std::shared_ptr<DataModel::Attachment>& attachment )
{
    for ( const auto& problem : problems )
    {
        if ( sProblemInvolves( problem, attachment ) )
            return true;
    }
    return false;
}

std::vector<std::shared_ptr<DataModel::Attachment>> sPartnersInProblems(
    const std::vector<AttachmentsCorrectness::Problem>& problems,
    const std::shared_ptr<DataModel::Attachment>& attachment )
{
    std::vector<std::shared_ptr<DataModel::Attachment>> partners;
    for ( const auto& problem : problems )
    {
        if ( !sProblemInvolves( problem, attachment ) )
            continue;

        const auto firstAttachment = problem.attachment.lock();
        const auto partner = firstAttachment == attachment ? problem.otherAttachment.lock() : firstAttachment;
        if ( partner && std::ranges::find( partners, partner ) == partners.end() )
            partners.push_back( partner );
    }
    return partners;
}

std::string sProblemsOfAttachment(
    const std::shared_ptr<DataModel::Attachment>& attachment,
    const std::vector<AttachmentsCorrectness::Problem>& problems )
{
    std::string text;
    for ( const auto& problem : problems )
    {
        if ( !sProblemInvolves( problem, attachment ) )
            continue;

        if ( !text.empty() )
            text += "<br>";
        text += problem.text;
    }
    return text;
}

Workflow::Attachments::Step* sAttachmentsStep()
{
    return dynamic_cast<Workflow::Attachments::Step*>( Workflow::getStep( WorkflowType::Attachments ) );
}

bool sCheckCheckbox( const char* label, const char* tooltip, bool& checkOn )
{
    const bool changed = SI::UI::checkbox( label, &checkOn );
    ImGuiHelpers::setEnabledTooltipIfHovered( tooltip );
    return changed;
}

std::string sCheckLabel( const DataModel::AttachmentCheck check )
{
    switch ( check )
    {
    case DataModel::AttachmentCheck::ToothContact:
        return s_tr( "Contact with the tooth" );
    case DataModel::AttachmentCheck::StageRange:
        return s_tr( "Empty stage range" );
    case DataModel::AttachmentCheck::OppositeJawTeeth:
        return s_tr( "Collision with the opposite jaw" );
    case DataModel::AttachmentCheck::OtherAttachments:
        return s_tr( "Collision with other attachments" );
    case DataModel::AttachmentCheck::GingivaCollision:
        return s_tr( "Collision with the gingiva" );
    case DataModel::AttachmentCheck::CloseToGum:
        return s_tr( "Too close to the gingiva" );
    case DataModel::AttachmentCheck::CloseToNeighbor:
        return s_tr( "Too close to a neighboring tooth" );
    }
    MLHelpers::fatalError( "Attachments: a check without its label" );
}

std::string sCheckTooltip( const DataModel::AttachmentCheck check )
{
    switch ( check )
    {
    case DataModel::AttachmentCheck::ToothContact:
        return s_tr( "An attachment that does not touch its tooth, or is sunk into it." );
    case DataModel::AttachmentCheck::StageRange:
        return s_tr( "An availability range that puts the attachment on no stage." );
    case DataModel::AttachmentCheck::OppositeJawTeeth:
        return s_tr( "An attachment that intersects a tooth of the opposite jaw." );
    case DataModel::AttachmentCheck::OtherAttachments:
        return s_tr( "Two attachments that intersect each other." );
    case DataModel::AttachmentCheck::GingivaCollision:
        return s_tr( "An attachment that intersects the gingiva. Checking it is noticeably slower." );
    case DataModel::AttachmentCheck::CloseToGum:
        return s_tr( "An attachment closer to the gingiva than the distance below." );
    case DataModel::AttachmentCheck::CloseToNeighbor:
        return s_tr( "An attachment closer than the distance below to a neighboring tooth or to its attachments." );
    }
    MLHelpers::fatalError( "Attachments: a check without its tooltip" );
}

std::string sChecksButtonTooltip( const DataModel::AttachmentCheckExceptions& exceptions )
{
    if ( exceptions.noChecks() )
        return s_tr( "No checks for this attachment. Click to change." );
    if ( !exceptions.any() )
        return s_tr( "Every check applies to this attachment. Click to change." );

    std::string switchedOff;
    for ( const DataModel::AttachmentCheck check : DataModel::cAttachmentChecks )
        if ( exceptions.isSwitchedOff( check ) )
            switchedOff += "\n- " + sCheckLabel( check );
    return fmt::format( f_tr( "Switched off for this attachment:{}\nClick to change." ), switchedOff );
}

std::string sAttachmentChecksExplanation()
{
    return _tr(
        "How the checks of an attachment work:\n"
        "- A check runs for this attachment only when it is switched on both here and in the Checks tab of the "
        "dialog. A tick here alone does not make it run: a check switched off in the Checks tab runs for no "
        "attachment.\n"
        "- \"No checks for this attachment\" takes it out of every check, whatever is ticked below.\n"
        "- A check between two attachments - another attachment, an attachment of the neighbor tooth - is measured "
        "only when both of them take part in it.\n"
        "- A new attachment starts with the checks its shape has in the library; they are copied when it is placed "
        "and can be changed here afterwards.\n"
        "- \"Apply to all attachments of this shape\" gives these checks to every attachment of the case with the "
        "same shape.\n"
        "- A change is undone with Undo." );
}

const char* sChecksButtonStyle( const DataModel::AttachmentCheckExceptions& exceptions )
{
    if ( exceptions.noChecks() )
        return SI::UI::cAttachmentChecksButtonNoChecksStyle;
    return exceptions.any() ? SI::UI::cAttachmentChecksButtonSomeOffStyle : SI::UI::cAttachmentChecksButtonStyle;
}

bool sCheckChoiceCombo(
    const char* label, const std::string& firstChoice, const std::string& secondChoice, const char* tooltip,
    bool& firstChosen )
{
    int choice = firstChosen ? 0 : 1;
    const bool changed = SI::UI::combo( label, &choice, { firstChoice, secondChoice } );
    ImGuiHelpers::setEnabledTooltipIfHovered( tooltip );
    if ( changed )
        firstChosen = choice == 0;
    return changed;
}

bool sCheckStagesCombo( bool& checkAllStages )
{
    return sCheckChoiceCombo(
        _tr( "Stages to check" ), s_tr( "Whole treatment plan" ), s_tr( "Current stage only" ),
        _tr( "Whole treatment plan: a problem found on any stage is shown on every stage, with the first stage it "
             "was found on. Current stage only: faster, shows the problems of the current stage." ),
        checkAllStages );
}

bool sCheckProblemsCombo( bool& checkAllProblems )
{
    bool firstProblemOnly = !checkAllProblems;
    const bool changed = sCheckChoiceCombo(
        _tr( "Problems of an attachment" ), s_tr( "The first one found" ),
        s_tr( "All of them (may slow the checks down)" ),
        _tr( "The first one found: an attachment is not checked any further once it has a problem. All of them: "
             "every problem is looked for, the list shows how many an attachment has and its tooltip names them." ),
        firstProblemOnly );
    checkAllProblems = !firstProblemOnly;
    return changed;
}

std::string sProblemCellText(
    const std::shared_ptr<DataModel::Attachment>& attachment,
    const std::vector<AttachmentsCorrectness::Problem>& problems )
{
    const auto problemCount = std::count_if(
        problems.begin(), problems.end(), [&attachment]( const AttachmentsCorrectness::Problem& problem )
        { return problem.attachment.lock() == attachment || problem.otherAttachment.lock() == attachment; } );
    return problemCount > 1 ? fmt::format( f_tr( "Problems: {}" ), problemCount )
                            : AttachmentsCorrectness::shortProblemText( attachment, problems );
}

// Changed only as the slider is let go: every change reruns the checks over all stages
bool sCheckDistanceSlider( const std::string& label, const float width, const bool checkOn, float& distance )
{
    ImGui::BeginDisabled( !checkOn );
    ImGui::SetNextItemWidth( width );
    SI::UI::slider( label.c_str(), distance, 0.1f, 3.f, "%.1f mm" );
    const bool changed = ImGui::IsItemDeactivatedAfterEdit();
    ImGui::EndDisabled();
    return changed;
}

} // namespace

struct PlaceAttachmentsDialogStyle : public BaseDialogStyle
{
    PlaceAttachmentsDialogStyle()
    {
        infoTooltipText_ =
            _t( "<b>What:</b><br><tab>Add movement-supporting attachments.<br><b>How:</b><br>"
                "<tab>1. Click <b>Load library</b> to load your attachments library.<br>"
                "<tab>2. Pick a shape and volume type.<br>"
                "<tab>3. Click <b>Place Attachment</b>, then place on a tooth.<br>"
                "<tab>4. Choose <b>Volume modification</b> mode of selected attachment.<br>"
                "<tab>5. Select stages for <b>Availability range</b> of selected attachment.<br>" );
    }
};

// static member
std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>> PlaceAttachmentsPlugin::libraries_;

PlaceAttachmentsPlugin::PlaceAttachmentsPlugin() : PluginParent( "Attachments", WorkflowType::Attachments )
{
    sInstance = this;
}

PlaceAttachmentsPlugin::~PlaceAttachmentsPlugin()
{
    sInstance = nullptr;
}

PlaceAttachmentsPlugin* PlaceAttachmentsPlugin::instance()
{
    return sInstance;
}

std::string PlaceAttachmentsPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();

    if ( const auto checkRevisionEditable = DataModel::checkRevisionEditable( DataModel::getActiveJawPair() );
         !checkRevisionEditable )
        return s_tr( "Attachments can be setup in Edit mode only" );

    // teeth are checked by SmileBasePlugin, through checkWorkflowTypeAvailable
    return {};
}

void PlaceAttachmentsPlugin::createDialogStyle_()
{
    style_ = std::make_unique<PlaceAttachmentsDialogStyle>();
}

void PlaceAttachmentsPlugin::connectListenersOnEnable_()
{
    // 9 (default is 10) give this plugin priority in catching events
    MR::MultiListener<
        MR::MouseDownListener, MR::MouseMoveListener, MR::MouseUpListener, MR::PreDrawListener,
        MR::PostDrawListener>::connect( viewer, 9, boost::signals2::at_front );
}

void PlaceAttachmentsPlugin::disconnectListenersOnDisable_()
{
    MR::MultiListener<
        MR::MouseDownListener, MR::MouseMoveListener, MR::MouseUpListener, MR::PreDrawListener,
        MR::PostDrawListener>::disconnect();
}

void PlaceAttachmentsPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::StageChanged || event.type() == Event::Type::AttachmentChecksChanged )
            {
                if ( DataModel::checkCaseOpened() )
                    refreshProblems_();
                return;
            }
            if ( event.type() == Event::Type::ConfigParamsChanged )
            {
                AttachmentProblemsHighlight::instance().adoptConfigChanges();
                if ( DataModel::checkCaseOpened() )
                    refreshProblems_();
                return;
            }
            if ( event.type() != Event::Type::RevisionLockChanged )
                return;
            const auto data = reinterpret_cast<const EventDataRevisionLockChanged*>( event.data() );
            if ( data && data->jawPair == DataModel::getActiveJawPair() && data->jawPair->isRevisionLocked() )
                enable( false );
        } );
}

void PlaceAttachmentsPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

bool PlaceAttachmentsPlugin::onSmilePluginEnable_()
{
    if ( libraries_.empty() )
    {
        initShapesLibraries_();
    }

    visualSettings_ = MLHelpers::getConfig<VisualSettings, "technical.Plugins.PlaceAttachmentsPlugin.VisualSettings">();
    snappingSettings_ =
        MLHelpers::getConfig<SnappingSettings, "technical.Plugins.PlaceAttachmentsPlugin.SnappingSettings">();
    applyChosenSnapDepth_();
    fitCorrectionParams_ = loadDefaultAttachmentFitCorrectionParams();
    showCorrectedAttachments_ = false;
    {
        const ShortcutConfig previewShortcut = getShortcutByName( cShowCorrectedAttachmentsShortcut );
        correctedAttachmentsHotkeyText_ =
            Shortcuts::ShortcutManager::getKeyFullString( { previewShortcut.key, (int)previewShortcut.modifier } );
    }
    autoSnapOnMrsMove_ = MLHelpers::getConfig<bool, "technical.Attachments.autoSnapOnMrsMove">();
    addMode_ = false;
    useScaleOfPreviousSelectedForInitialPlacement_ = true;
    defaultScaling_ = MR::Vector3f::diagonal( 1.f );

    selectAndChangeStageOnClick_ = MLHelpers::getConfig<bool, "technical.Attachments.selectAndChangeStageOnClick">();
    AttachmentProblemsHighlight::instance().setDialogOpen( true );
    editedCheckSettings_ = AttachmentsCorrectness::sessionCheckSettings();
    showOnlyProblemAttachments_ = false;
    copiedRange_.reset();
    copiedVolumeType_.reset();
    copiedCheckExceptions_.reset();
    rangeBeforeSliderEdit_.reset();
    problemsStale_ = false;

    attachProposalGfx_ = std::make_shared<MR::ObjectMesh>();
    attachProposalGfx_->setAncillary( true );
    attachProposalGfx_->setPickable( false );
    attachProposalGfx_->setFrontColor(
        Coloring::attachmentColor( DataModel::Attachment::VolumeModificationType::VOLUME_ADD ), false );
    attachProposalGfx_->setVisualizeProperty(
        true, MR::MeshVisualizePropertyType::OnlyOddFragments, MR::ViewportMask::all() );
    attachProposalGfx_->setFlatShading( true );

    // make selection
    if ( !libraries_.empty() )
    {
        currentAttachmentLib_ = libraries_.front();
        currentAttachmentShape_ = currentAttachmentLib_->getShapes().front();
        updateProposalGfx_();
    }

    collectPlacedAttachments_();

    problems_ =
        AttachmentsCorrectness::check( DataModel::getActiveJawPair(), AttachmentsCorrectness::sessionCheckSettings() );
    applyProblemColors_();

    setupMRS_();

    if ( MLHelpers::getConfig<bool, "technical.Attachments.showCollisionsByDefault">() )
        if ( auto collisionsPlugin = AttachmentCollisionsPlugin::instance() )
            PluginsManager::activatePlugin( collisionsPlugin );

    // while tool is open, it is who places for walk over path
    if ( const auto step = sAttachmentsStep() )
        step->setStartWork( [this]( const std::shared_ptr<DataModel::JawPair>& jawPair ) { placeForRun_( jawPair ); } );

    return true;
}

bool PlaceAttachmentsPlugin::onSmilePluginDisable_()
{
    // closed tool places for nobody
    if ( const auto step = sAttachmentsStep() )
        step->setStartWork( {} );

    resetMRS_();

    showCorrectedAttachments_ = false;
    clearCorrectedAttachmentsPreview_();

    if ( attachProposalGfx_ )
    {
        attachProposalGfx_->detachFromParent();
        attachProposalGfx_.reset();
    }

    currentAttachmentLib_.reset();
    currentAttachmentShape_.reset();

    clearAttachmentSelection_();

    placedAttachments_.clear();
    selectedPlacedAttachment_.reset();
    problems_.clear();
    AttachmentProblemsHighlight::instance().setDialogOpen( false );

    return true;
}

void PlaceAttachmentsPlugin::visibilityOnEnable_()
{
    Visibility::setAttachmentsVisible( true, DataModel::getActiveJawPair() );
}

void PlaceAttachmentsPlugin::setupMRS_()
{
    compassPlugin_ = ExperimentalCompassPlugin::instance();
    if ( !compassPlugin_ )
        return;

    ExperimentalCompassPlugin::SetupObject object;
    object.pick = [this]( const std::shared_ptr<MR::Object>& obj )
    {
        if ( showCorrectedAttachments_ )
            return false;

        if ( std::dynamic_pointer_cast<DataModel::Attachment>( obj ) )
        {
            return true;
        }
        return false;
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
            const auto data = (CompassEventData*)event.data();
            if ( !data || !data->picked || data->picked.key != registeredCompassObject_ )
                return;

            if ( event.type() == CompassEvent::Type::StartModify )
            {
                if ( auto attachmentObj = std::dynamic_pointer_cast<DataModel::Attachment>( data->picked.obj ) )
                {
                    MR::AppendHistory<MR::ChangeXfAction>( _t( "Move Attachment" ), attachmentObj );
                }
            }
            else if ( event.type() == CompassEvent::Type::EndModify )
            {
                if ( auto attachmentObj = std::dynamic_pointer_cast<DataModel::Attachment>( data->picked.obj ) )
                {
                    if ( autoSnapOnMrsMove_ )
                    {
                        MR::AffineXf3f updatedXfFromShape = snappedXf( *attachmentObj, snappingSettings_ );
                        attachmentObj->setXf( updatedXfFromShape );
                        compassPlugin_->setupCompass();

                        if ( useScaleOfPreviousSelectedForInitialPlacement_ )
                        {
                            defaultScaling_ = computeAttachmentScaling_( *attachmentObj );
                        }
                    }

                    recheckAttachment_( attachmentObj );
                }
            }
        } );
}

void PlaceAttachmentsPlugin::resetMRS_()
{
    if ( !compassPlugin_ )
        return;

    compassConnection_.disconnect();
    compassPlugin_->unregisterObject( registeredCompassObject_ );
    if ( !compassPlugin_->isAvailable() )
        compassPlugin_->enable( false );
}

bool PlaceAttachmentsPlugin::onMouseDown_( MR::MouseButton btn, int /*modifiers*/ )
{
    if ( btn != MR::MouseButton::Left )
    {
        return false;
    }

    MR::Viewport& viewport = MR::getViewerInstance().viewport();
    auto [obj, pick] = viewport.pick_render_object();
    // Empty space, a tooth, the gingiva - everything but an attachment drops the selection, unless this
    // very click is about to place one.
    const bool onAttachment = std::dynamic_pointer_cast<DataModel::Attachment>( obj ) != nullptr;
    const bool willPlace = addMode_ && currentAttachmentShape_ && std::dynamic_pointer_cast<DataModel::Tooth>( obj );
    const bool onOtherDentalObject =
        !onAttachment && std::dynamic_pointer_cast<DataModel::DentalMeshObject>( obj ) != nullptr;
    // Compass handles are drawn over the teeth without depth test, so the pick can return the tooth behind one
    const bool onCompassHandle = compassPlugin_ && compassPlugin_->isActive() && compassPlugin_->isControlHovered();
    pressedToDeselectAt_ = ( !obj || onOtherDentalObject ) && !willPlace && !onCompassHandle
        ? std::optional( MR::getViewerInstance().mouseController().getMousePos() )
        : std::nullopt;
    if ( obj )
    {
        if ( addMode_ && currentAttachmentShape_ != nullptr )
        {
            if ( auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
            {
                Logs::info( "Place new attachment: {}", DataModel::Attachment::TypeName() );
                clearAttachmentSelection_();

                attachProposalGfx_->detachFromParent();

                // make attachment
                auto attachment = std::make_shared<DataModel::Attachment>();
                attachment->setMesh( attachProposalGfx_->varMesh() );
                attachment->setName( DataModel::Attachment::TypeName() );
                attachment->setFlatShading( true );

                // Set own fields
                attachment->setShapeName( currentAttachmentShape_->getShapeName() );
                attachment->setLibraryName( currentAttachmentLib_->getLibraryName() );
                const MR::AffineXf3f xfFromShape = makeXfFromPickPoint_( *toothObj, pick );
                // Store original rotation matrix (without scaling) for consistent scaling application
                const MR::Matrix3f originalRotation = xfFromShape.A;

                // Or to transform mesh?
                // In future I want to share library shapes and keep only transform (in backup particularly)
                attachment->setXf( xfFromShape );
                assert( attachment->getXfFromShape() == xfFromShape );

                attachment->setLocked( true ); // Xf cannot be changed manually in the scene list.
                attachment->setMeshProtectedPropertyType( DataModel::MeshProtectedPropertyType::Full );

                auto params = currentAttachmentShape_->getVolumeModificationParams();
                attachment->setVolumeModificationType( params.defaultVolumeModificationType );

                attachment->setCheckExceptions( currentAttachmentShape_->getCheckExceptions() );

                if ( copiedVolumeType_ )
                    attachment->setVolumeModificationType( *copiedVolumeType_ );
                if ( copiedRange_ )
                    attachment->setAvailabilityRange( *copiedRange_ );
                // the checks of another shape do not carry over when a different shape was picked after "Copy"
                if ( copiedCheckExceptions_ && copiedCheckExceptionsShape_.lock() == currentAttachmentShape_ )
                    attachment->setCheckExceptions( *copiedCheckExceptions_ );
                copiedVolumeType_.reset();
                copiedRange_.reset();
                copiedCheckExceptions_.reset();

                // If attachment is NO_VOLUME_MODIFICATION make it subtractive.
                // No support for NO_VOLUME_MODIFICATION currently.
                if ( attachment->getVolumeModificationType() ==
                     DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION )
                {
                    attachment->setVolumeModificationType(
                        sRestrictModType( attachment->getVolumeModificationType() ) );
                }

                // Extra positioning (includes info about type of attachment)
                // Note that attachment does not have parent yet.
                // snappedXf works with unscaled transform for correct calculations
                MR::AffineXf3f updatedXfFromShape = snappedXf( *attachment, *toothObj, snappingSettings_ );

                // Apply scaling to original rotation matrix (same as in preview) for consistency
                // Scale in local space: rotation * scaling (scale along local axes after rotation)
                const MR::Matrix3f scalingMatrix = MR::Matrix3f::scale( defaultScaling_ );
                attachment->setXf( MR::AffineXf3f( originalRotation * scalingMatrix, updatedXfFromShape.b ) );

                MR::AppendHistory<SI::HistoryActions::DentalObjectAddRemoveAction>(
                    _t( "Add attachment" ), attachment, MR::ChangeSceneAction::Type::AddObject );
                DataModel::addAttachment( toothObj, attachment );

                updateAttachmentSelection_( std::move( attachment ) );
                recheckAttachment_( selectedAttachment_ );

                Logs::info(
                    "Attachment added. Shape name: '{}' Library name: '{}'", currentAttachmentShape_->getShapeName(),
                    currentAttachmentLib_->getLibraryName() );

                {
                    PlacedAttachmentData attachmentData;
                    attachmentData.tid = toothObj->getToothID();
                    attachmentData.attachment = selectedAttachment_;
                    placedAttachments_.emplace_back( std::move( attachmentData ) );
                }

                if ( compassPlugin_ )
                {
                    if ( !compassPlugin_->isEnabled() )
                    {
                        PluginsManager::activatePlugin( compassPlugin_ );
                    }
                    if ( compassPlugin_->isEnabled() )
                    {
                        compassPlugin_->pickObject( selectedAttachment_ );
                    }
                }

                addMode_ = false;

                return true;
            }
            else if ( auto attachmentObj = std::dynamic_pointer_cast<DataModel::Attachment>( obj ) )
            {
                clearAttachmentSelection_();
                updateAttachmentSelection_( std::move( attachmentObj ) );
                searchLibraryAndShapeFromSelected_();
                updateProposalGfx_();

                if ( compassPlugin_ && compassPlugin_->isActive() )
                {
                    attachProposalGfx_->detachFromParent();

                    compassPlugin_->reset();
                    compassPlugin_->pickObject( selectedAttachment_ );

                    addMode_ = false;
                    return true;
                }
            }
        }
        else
        {
            if ( auto attachmentObj = std::dynamic_pointer_cast<DataModel::Attachment>( obj ) )
            {
                Logs::info( "Select attachment by mouse  " );
                updateAttachmentSelection_( std::move( attachmentObj ) );
                searchLibraryAndShapeFromSelected_();
                updateProposalGfx_();
            }
        }
    }
    return false;
}

bool PlaceAttachmentsPlugin::onMouseMove_( int /*x*/, int /*y*/ )
{
    MR::Viewport& viewport = MR::getViewerInstance().viewport();
    attachProposalGfx_->detachFromParent();

    if ( addMode_ )
    {
        auto [obj, pick] = viewport.pick_render_object();
        if ( obj )
        {
            if ( auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
            {
                obj->addChild( attachProposalGfx_ );

                const MR::AffineXf3f xfFromShape = makeXfFromPickPoint_( *toothObj, pick );
                // Apply scaling to rotation matrix for preview
                // Scale in local space: rotation * scaling (scale along local axes after rotation)
                const MR::Matrix3f scalingMatrix = MR::Matrix3f::scale( defaultScaling_ );
                attachProposalGfx_->setXf( MR::AffineXf3f( xfFromShape.A * scalingMatrix, xfFromShape.b ) );
                return true;
            }
        }
    }

    return false;
}

bool PlaceAttachmentsPlugin::onMouseUp_( MR::MouseButton btn, int /*modifiers*/ )
{
    const auto pressedAt = std::exchange( pressedToDeselectAt_, std::nullopt );
    if ( btn != MR::MouseButton::Left || !pressedAt )
        return false;

    // A press that neither hit anything nor turned into a drag: rotating the scene starts the same way,
    // and a finger on a tablet never lands twice on the same pixel.
    constexpr int cDragThreshold = 4;
    const auto released = MR::getViewerInstance().mouseController().getMousePos();
    if ( std::abs( released.x - pressedAt->x ) > cDragThreshold ||
         std::abs( released.y - pressedAt->y ) > cDragThreshold )
        return false;

    clearAttachmentSelection_();
    return false;
}

void PlaceAttachmentsPlugin::preDraw_()
{
    // If we clicked on another object and mrs goes to another object - makes sense to drop attachment selection here.
    if ( selectedAttachment_ )
    {
        if ( compassPlugin_ && compassPlugin_->isActive() )
        {
            if ( auto objectWithCompass = compassPlugin_->getPickedObject();
                 objectWithCompass && selectedAttachment_ != objectWithCompass )
            {
                clearAttachmentSelection_();
            }
        }
    }

    if ( selectedAttachment_ )
    {
        // we might have deleted object from scene with undo shortcut
        if ( !selectedAttachment_->parent() )
        {
            clearAttachmentSelection_();
        }
    }

    updateCorrectedAttachmentsPreviewIfNeeded_();
}

void PlaceAttachmentsPlugin::postDraw_()
{
    const float menuScaling = MR::UI::scale();
    if ( !selectedAttachment_ || showCorrectedAttachments_ )
        return;
    // Gui2D also processes this frame's selection click, before the newly shown button is visible.
    if ( deleteButtonDrawedAttachment_ == selectedAttachment_ )
    {
        const MR::ViewportMask globalVisibilityMask = selectedAttachment_->globalVisibilityMask();
        const MR::Vector3f c = selectedAttachment_->getBoundingBox().center();
        for ( MR::Viewport& viewport : viewer->getViewports() )
        {
            if ( globalVisibilityMask.contains( viewport.id ) )
            {
                ImVec2 windowPos =
                    ::transformToScreenCoords( viewport, selectedAttachment_->worldXf( viewport.id )( c ) );

                // The side the png used to come in, now asked for and rasterized at it
                constexpr float cCrossSideUnscaled = 24.f;
                const ImVec2 imageSize( cCrossSideUnscaled * menuScaling, cCrossSideUnscaled * menuScaling );
                auto texture = HelpersUI::getCrossTexture( { imageSize.x, imageSize.y } );

                windowPos.x += 0.5f * imageSize.x;
                windowPos.y -= 0.5f * imageSize.y;

                HelpersUI::Gui2D::ImageButtonParams imageButtonParams;
                imageButtonParams.textureId = texture->getImTextureId();
                imageButtonParams.imageSize = imageSize;
                imageButtonParams.alignment = { 0.f, 1.f };
                imageButtonParams.viewportId = viewport.id;
                if ( HelpersUI::Gui2D::drawImageButton( windowPos, imageButtonParams ) )
                {
                    deleteAttachment_( selectedAttachment_ );
                }
            }
        }
    }
    else
        deleteButtonDrawedAttachment_ = selectedAttachment_;
}

MR::AffineXf3f PlaceAttachmentsPlugin::makeXfFromPickPoint_(
    const DataModel::Tooth& toothObj, const MR::PointOnObject& pick ) const
{
    return AttachmentPlacement::frameFromSurface(
        *toothObj.meshPtr(), pick.face, pick.point, toothObj.getOcclusalDirection() );
}

void PlaceAttachmentsPlugin::updateAttachmentSelection_( std::shared_ptr<DataModel::Attachment> attachmentObj )
{
    clearAttachmentSelection_();
    if ( attachmentObj )
    {
        selectedAttachment_ = std::move( attachmentObj );
        // The row of the table stands for the same attachment, wherever the selection came from.
        selectedPlacedAttachment_ = selectedAttachment_;
        scrollToSelectedRow_ = true;
        // The tab that describes it is there to be asked for only while the bar is
        if ( isFullInterface_() )
            orderedTab_ = TabType::Placed;

        if ( useScaleOfPreviousSelectedForInitialPlacement_ )
        {
            defaultScaling_ = computeAttachmentScaling_( *selectedAttachment_ );
        }

        if ( auto parent = dynamic_cast<MR::ObjectMesh*>( selectedAttachment_->parent() ) )
        {
            // this is effectively transparent with better quality but not adjustable level of transparency
            parent->setVisualizeProperty(
                visualSettings_.parentTransparency.onlyOddFragments, MR::MeshVisualizePropertyType::OnlyOddFragments,
                MR::ViewportMask::all() );

            parent->setGlobalAlphaForAllViewports( visualSettings_.parentTransparency.globalAlpha );

            parentOfSelectedAttachment_ = std::dynamic_pointer_cast<MR::ObjectMesh>( parent->getSharedPtr() );
        }
    }
}

void PlaceAttachmentsPlugin::clearAttachmentSelection_()
{
    rangeBeforeSliderEdit_.reset();
    selectedPlacedAttachment_.reset();
    deleteButtonDrawedAttachment_.reset();

    if ( selectedAttachment_ )
    {
        if ( parentOfSelectedAttachment_ )
        {
            parentOfSelectedAttachment_->setVisualizeProperty(
                false, MR::MeshVisualizePropertyType::OnlyOddFragments, MR::ViewportMask::all() );
            parentOfSelectedAttachment_->setGlobalAlphaForAllViewports( 255 );
        }

        selectedAttachment_.reset();
        parentOfSelectedAttachment_.reset();

        if ( compassPlugin_ && compassPlugin_->isActive() )
        {
            compassPlugin_->reset();
        }
    }
}

void PlaceAttachmentsPlugin::deleteAllAttachments_()
{
    // Under one history action, so that one undo brings the whole jaw back rather than one attachment.
    std::vector<std::shared_ptr<DataModel::Attachment>> toDelete;
    toDelete.reserve( placedAttachments_.size() );
    for ( const auto& data : placedAttachments_ )
    {
        if ( auto attachment = data.attachment.lock() )
            toDelete.push_back( attachment );
    }
    if ( toDelete.empty() )
        return;

    {
        SCOPED_HISTORY( _t( "Delete all attachments" ) );
        for ( const auto& attachment : toDelete )
            deleteAttachment_( attachment );
    }

    collectPlacedAttachments_();
    updateAttachmentsStatus_();
    MR::pushNotification(
        { .text = fmt::format( f_tr( "Attachments deleted: {}" ), toDelete.size() ),
          .type = MR::NotificationType::Info } );
}

void PlaceAttachmentsPlugin::deleteAttachment_( std::shared_ptr<DataModel::Attachment> attachmentObj )
{
    Logs::info( "Delete Attachment: {}", attachmentObj->name() );
    // For history undo with correct color
    if ( selectedAttachment_ == attachmentObj )
    {
        clearAttachmentSelection_();
    }

    // Clear selected placed attachment if it matches the deleted one
    auto selectedPlaced = selectedPlacedAttachment_.lock();
    if ( selectedPlaced == attachmentObj )
    {
        selectedPlacedAttachment_.reset();
    }

    placedAttachments_.erase(
        std::remove_if(
            placedAttachments_.begin(), placedAttachments_.end(),
            [&]( const PlacedAttachmentData& data )
            {
                auto a = data.attachment.lock();
                return !a || a == attachmentObj;
            } ),
        placedAttachments_.end() );

    problemsStale_ = true;
    std::erase_if(
        problems_, [&attachmentObj]( const AttachmentsCorrectness::Problem& problem )
        { return problem.attachment.lock() == attachmentObj || problem.otherAttachment.lock() == attachmentObj; } );
    applyProblemColors_();

    MR::AppendHistory<SI::HistoryActions::DentalObjectAddRemoveAction>(
        _t( "Delete attachment" ), attachmentObj, MR::ChangeSceneAction::Type::RemoveObject );

    DataModel::removeAttachment( attachmentObj ); // sends ObjectRemoved

    // Note: required at the moment. Test before remove.
    // Compass might have been attached to attachment object. Just reset it.
    if ( compassPlugin_ && compassPlugin_->isActive() )
    {
        if ( attachmentObj == compassPlugin_->getPickedObject() )
        {
            compassPlugin_->reset();
        }
    }
}

void PlaceAttachmentsPlugin::drawVolumeModifierChoice_()
{
    ImGui::Text( "%s", _tr( "Volume modification:" ) );

    // If attachment is NO_VOLUME_MODIFICATION make it additive.
    // No support for NO_VOLUME_MODIFICATION currently.
    if ( selectedAttachment_->getVolumeModificationType() ==
         DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION )
    {
        selectedAttachment_->setVolumeModificationType(
            sRestrictModType( selectedAttachment_->getVolumeModificationType() ) );
        Coloring::applyDefaultAppearance( selectedAttachment_ );
        applyProblemColors_();
    }

    int currentModificationType = (int)selectedAttachment_->getVolumeModificationType();
    int modificationType = currentModificationType;

    const auto additiveLabel = s_tr( "Additive" ) + "##popup";
    SI::UI::radioButton(
        additiveLabel.c_str(), &modificationType, (int)DataModel::Attachment::VolumeModificationType::VOLUME_ADD );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Add material to the tooth surface with the attachment." ) );

    ImGui::SameLine();

    const auto subtractiveLabel = s_tr( "Subtractive" ) + "##popup";
    SI::UI::radioButton(
        subtractiveLabel.c_str(), &modificationType,
        (int)DataModel::Attachment::VolumeModificationType::VOLUME_SUBTRACT );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Create a recess by removing material from the tooth surface." ) );

    // Do not show it for user currently.
    // SI::UI::radioButton(
    //     "Nothing##popup", &modificationType,
    //     (int)DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION );

    if ( modificationType != currentModificationType )
    {
        selectedAttachment_->setVolumeModificationType(
            (DataModel::Attachment::VolumeModificationType)modificationType );
        Coloring::applyDefaultAppearance( selectedAttachment_ );

        MR::AffineXf3f updatedXfFromShape = snappedXf( *selectedAttachment_, snappingSettings_ );
        selectedAttachment_->setXf( updatedXfFromShape );

        recheckAttachment_( selectedAttachment_ );

        // update mrs if active on this object
        if ( compassPlugin_ )
        {
            if ( compassPlugin_->isEnabled() && compassPlugin_->getPickedObject() == selectedAttachment_ )
            {
                compassPlugin_->setupCompass();
            }
        }
    }
}

void PlaceAttachmentsPlugin::drawStagesAdjust_()
{
    ImGui::Text( "%s", _tr( "Availability range:" ) );

    DataModel::Attachment::AvailabilityRange range = selectedAttachment_->getAvailabilityRange();
    const SI::UI::StageRangeEdit rangeEdit =
        SI::UI::drawStageRangeSliders( range.stageStart, range.stageEnd, sAttachmentJawType( *selectedAttachment_ ) );

    if ( rangeEdit.editStarted )
        rangeBeforeSliderEdit_ = selectedAttachment_->getAvailabilityRange();

    if ( rangeEdit.changed )
    {
        selectedAttachment_->setAvailabilityRange( range );
        problemsStale_ = true;

        EventDataAttachmentAvailbilityRangeChanged eventData{ selectedAttachment_ };
        DataModel::signal()( { Event::Type::AttachmentAvailabilityRangeChanged, &eventData } );
    }

    if ( rangeEdit.editFinished )
    {
        if ( rangeBeforeSliderEdit_ && *rangeBeforeSliderEdit_ != selectedAttachment_->getAvailabilityRange() )
        {
            MR::AppendHistory<SI::HistoryActions::AttachmentAvailabilityRangeChanged>(
                _t( "Change attachment stage range" ), selectedAttachment_, rangeBeforeSliderEdit_ );
            recheckAttachment_( selectedAttachment_ );
        }
        rangeBeforeSliderEdit_.reset();
    }
}

std::string PlaceAttachmentsPlugin::attachmentEditingDisableReason_() const
{
    if ( !showCorrectedAttachments_ )
        return {};

    return s_tr( "Switch off \"Show corrected attachments\" to edit attachments" );
}

void PlaceAttachmentsPlugin::toggleCorrectedAttachmentsPreview()
{
    showCorrectedAttachments_ = !showCorrectedAttachments_;

    if ( showCorrectedAttachments_ )
    {
        addMode_ = false;
        // The compass keeps an attachment it grabbed before the preview turned editing off
        if ( compassPlugin_ && compassPlugin_->isActive() &&
             std::dynamic_pointer_cast<DataModel::Attachment>( compassPlugin_->getPickedObject() ) )
            compassPlugin_->reset();
    }

    updateCorrectedAttachmentsPreviewIfNeeded_();
}

std::vector<PlaceAttachmentsPlugin::CorrectedAttachmentSource> PlaceAttachmentsPlugin::
    collectCorrectedAttachmentSources_() const
{
    const int activeStage = DataModel::getActiveStageIndex();

    std::vector<CorrectedAttachmentSource> sources;
    for ( const PlacedAttachmentData& attachmentData : placedAttachments_ )
    {
        const auto attachment = attachmentData.attachment.lock();
        if ( !attachment || !attachment->isAvailableOnStage( activeStage ) )
            continue;

        if ( attachment->getVolumeModificationType() != DataModel::Attachment::VolumeModificationType::VOLUME_ADD )
            continue;

        const auto glueToObject = dynamic_cast<const DataModel::DentalMeshObject*>( attachment->parent() );
        if ( !glueToObject )
            continue;

        sources.push_back(
            { attachment, attachment->sharedMesh(), attachment->getXfFromShape(), glueToObject->worldXf() } );
    }

    return sources;
}

void PlaceAttachmentsPlugin::updateCorrectedAttachmentsPreviewIfNeeded_()
{
    if ( !showCorrectedAttachments_ )
    {
        clearCorrectedAttachmentsPreview_();
        return;
    }

    // A drag reports a new transform every frame, and the whole preview is far too heavy to rebuild that often
    if ( ImGui::GetIO().MouseDown[ImGuiMouseButton_Left] )
        return;

    const int activeStage = DataModel::getActiveStageIndex();
    std::vector<CorrectedAttachmentSource> sources = collectCorrectedAttachmentSources_();
    // previewStageIndex_ is -1 while nothing is built, so a fresh preview never matches
    if ( activeStage == previewStageIndex_ && sources == correctedAttachmentSources_ )
        return;

    clearCorrectedAttachmentsPreview_();

    MR::Mesh previewMesh;
    for ( const CorrectedAttachmentSource& source : sources )
    {
        const auto glueToObject = dynamic_cast<const DataModel::DentalMeshObject*>( source.attachment->parent() );
        if ( !glueToObject )
            continue;

        auto corrected = correctedAttachmentMesh( *source.attachment, *glueToObject, fitCorrectionParams_ );
        if ( !corrected )
            continue;

        corrected->transform( source.toothWorldXf );
        previewMesh.addMesh( *corrected );
        ++correctedAttachmentCount_;
    }

    previewStageIndex_ = activeStage;
    correctedAttachmentSources_ = std::move( sources );

    if ( correctedAttachmentCount_ == 0 )
        return;

    correctedAttachmentsGfx_ = std::make_shared<MR::ObjectMesh>();
    correctedAttachmentsGfx_->setName( "Corrected attachments preview" );
    correctedAttachmentsGfx_->setAncillary( true );
    correctedAttachmentsGfx_->setPickable( false );
    correctedAttachmentsGfx_->setFlatShading( true );
    // The copy coincides with the attachment everywhere but the bottom, so drawn solid the two z-fight
    correctedAttachmentsGfx_->setVisualizeProperty(
        true, MR::MeshVisualizePropertyType::OnlyOddFragments, MR::ViewportMask::all() );
    correctedAttachmentsGfx_->setFrontColor(
        MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.AttachmentCorrected">(), false );
    correctedAttachmentsGfx_->setMesh( std::make_shared<MR::Mesh>( std::move( previewMesh ) ) );
    MR::SceneRoot::get().addChild( correctedAttachmentsGfx_ );
}

void PlaceAttachmentsPlugin::clearCorrectedAttachmentsPreview_()
{
    if ( correctedAttachmentsGfx_ )
    {
        correctedAttachmentsGfx_->detachFromParent();
        correctedAttachmentsGfx_.reset();
    }

    correctedAttachmentSources_.clear();
    previewStageIndex_ = -1;
    correctedAttachmentCount_ = 0;
}

void PlaceAttachmentsPlugin::drawCorrectedAttachmentsControls_()
{
    const std::string previewLabel = correctedAttachmentsHotkeyText_.empty()
        ? s_tr( "Show corrected attachments" )
        : fmt::format( f_tr( "Show corrected attachments ({})" ), correctedAttachmentsHotkeyText_ );

    bool showPreview = showCorrectedAttachments_;
    if ( SI::UI::checkbox( previewLabel.c_str(), &showPreview ) )
        toggleCorrectedAttachmentsPreview();

    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Show a copy of every additive attachment of this stage with its bottom extruded into the tooth, the "
             "way the export merges it. The attachments themselves are not changed." ) );

    if ( !showCorrectedAttachments_ )
        return;

    ImGui::Text(
        "%s",
        fmt::format(
            f_tr( "Corrected {} of {} attachments" ), correctedAttachmentCount_, correctedAttachmentSources_.size() )
            .c_str() );
    ImGui::Text( "%s", _tr( "Attachments cannot be edited while the preview is shown." ) );
}

void PlaceAttachmentsPlugin::drawCorrectnessControls_()
{
    SI::UI::sectionHeaderInline( _tr( "Correctness" ) );

    const float buttonWidth = ImGuiHelpers::calcItemWidth( 1 );
    const auto checkLabel = s_tr( "Check Correctness" ) + "##PlaceAttachmentsPlugin";
    if ( SI::UI::button(
             SI::UI::ButtonType::Tertiary, checkLabel.c_str(), { buttonWidth, 0.f },
             _tr( "Check all attachments on all stages: attachments not adhering to their tooth, empty "
                  "availability ranges and intersections with the opposite jaw, with other attachments and with "
                  "the gingiva." ) ) )
    {
        runCorrectnessCheck_();
    }
}

void PlaceAttachmentsPlugin::placeAutomatically_()
{
    const auto& preset = AttachmentPresets::currentPreset();
    for ( const auto& problem : AttachmentPresets::validate( preset ) )
        Logs::warn( "Attachment preset: {}", problem );

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    const auto plan = AttachmentPlacement::planByPreset(
        jawPair, preset, libraries_, skipTeethWithAnyAttachment_, snappingSettings_ );

    int placed = 0;
    // Teeth the preset did ask for and the run could not serve: a shape no library holds, or a crown the
    // ray missed. Named, not counted - three numbers say more than "3".
    std::vector<std::string> failedTeeth;
    // Teeth the preset answers nothing for, and teeth this very activator already stands on: neither is
    // a problem, and both are worth counting - most of a jaw usually falls into the first.
    int notNeeded = 0;
    int alreadyThere = 0;
    // Teeth left alone only because the option above the button is on: they carry something else.
    int carryingOther = 0;
    // One line per tooth for the dialog that ends the run, in the numbering the user reads teeth in.
    std::vector<std::string> placedLines;
    std::vector<std::string> problems;
    // The shapes the preset asks for and the loaded libraries do not hold, by activator: a preset written
    // for another library misses on every tooth, and one line about it says more than twenty-eight.
    std::map<std::string, std::pair<std::string, std::string>> missingShapes;
    {
        SCOPED_HISTORY( _t( "Place attachments automatically" ) );
        for ( const auto& toothPlan : plan )
        {
            switch ( toothPlan.outcome )
            {
            case AttachmentPlacement::Outcome::NotNeeded:
                ++notNeeded;
                break;
            case AttachmentPlacement::Outcome::AlreadyThere:
                ++alreadyThere;
                break;
            case AttachmentPlacement::Outcome::CarryingOther:
                ++carryingOther;
                break;
            case AttachmentPlacement::Outcome::UnknownActivator: // validate() has said so already, above
            case AttachmentPlacement::Outcome::NoPlaceOnCrown:
                failedTeeth.push_back( toString( toothPlan.tooth ) );
                break;
            case AttachmentPlacement::Outcome::NoShape:
                missingShapes.try_emplace( toothPlan.activator, toothPlan.library, toothPlan.shapeName );
                failedTeeth.push_back( toString( toothPlan.tooth ) );
                break;
            case AttachmentPlacement::Outcome::StaleActivator:
                problems.push_back(
                    fmt::format(
                        f_tr( "Tooth {} keeps \"{}\" of a preset that no longer names it, and was left alone" ),
                        toString( toothPlan.tooth ), toothPlan.staleActivator ) );
                Logs::warn( "{}", problems.back() );
                break;
            case AttachmentPlacement::Outcome::Place:
                {
                    auto attachment = DataModel::makeAttachment( toothPlan.geometry );
                    MR::AppendHistory<SI::HistoryActions::DentalObjectAddRemoveAction>(
                        _t( "Add attachment" ), attachment, MR::ChangeSceneAction::Type::AddObject );
                    DataModel::addAttachment( DataModel::getTooth( jawPair, toothPlan.tooth ), attachment );
                    ++placed;
                    placedLines.push_back(
                        fmt::format(
                            f_tr( "Tooth {}: \"{}\"" ), toString( toothPlan.tooth ),
                            AttachmentPresets::activatorName( preset, toothPlan.activator ) ) );
                    break;
                }
            }
        }
    }

    for ( const auto& [activatorId, shape] : missingShapes )
    {
        problems.push_back(
            fmt::format(
                f_tr( "\"{}\" wants the shape \"{}\" of library \"{}\", which no loaded library holds" ),
                AttachmentPresets::activatorName( preset, activatorId ), shape.second, shape.first ) );
    }

    collectPlacedAttachments_();
    updateAttachmentsStatus_();

    // The dialog says which tooth got what and how the rest of the jaw was read; the notification only
    // says how it went.
    std::vector<std::string> report;
    if ( !placedLines.empty() )
    {
        report.push_back( s_tr( "Placed:" ) );
        report.insert( report.end(), placedLines.begin(), placedLines.end() );
    }
    else if ( problems.empty() )
    {
        report.push_back( s_tr( "This setup needs no automatically placed attachments." ) );
    }

    if ( notNeeded > 0 || alreadyThere > 0 || carryingOther > 0 )
    {
        if ( !report.empty() )
            report.push_back( "" );
        if ( notNeeded > 0 )
            report.push_back( fmt::format( f_tr( "Teeth skipped, the preset asks nothing for them: {}" ), notNeeded ) );
        if ( alreadyThere > 0 )
            report.push_back(
                fmt::format( f_tr( "Teeth already carrying what the preset asks for: {}" ), alreadyThere ) );
        if ( carryingOther > 0 )
            report.push_back(
                fmt::format( f_tr( "Teeth left alone, they already carry another attachment: {}" ), carryingOther ) );
    }

    if ( !failedTeeth.empty() )
    {
        if ( !report.empty() )
            report.push_back( "" );
        std::string teethList;
        for ( const auto& label : failedTeeth )
            teethList += ( teethList.empty() ? "" : ", " ) + label;
        report.push_back( fmt::format( f_tr( "Could not place on teeth: {}" ), teethList ) );
    }

    if ( !problems.empty() )
    {
        if ( !report.empty() )
            report.push_back( "" );
        report.insert( report.end(), problems.begin(), problems.end() );
    }

    MR::pushNotification(
        { .text = failedTeeth.empty() ? fmt::format( f_tr( "Attachments placed automatically: {}" ), placed )
                                      : fmt::format(
                                            f_tr( "Attachments placed automatically: {}, could not place on {} teeth" ),
                                            placed, failedTeeth.size() ),
          .type = problems.empty() ? MR::NotificationType::Info : MR::NotificationType::Warning } );

    // Queued before the check below, so that what was placed is read first and the collisions after it.
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = problems.empty() ? HelpersUI::ModalDialogType::Info : HelpersUI::ModalDialogType::Warning,
          .name = s_tr( "Automatic Placement" ),
          .texts = report } );

    // Collisions are the orthodontist's call for now, so the run ends where a manual one does: with the
    // same check, showing what to look at.
    runCorrectnessCheck_();
}

Workflow::IWorkflowState::Work PlaceAttachmentsPlugin::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto step = sAttachmentsStep();
    return step && isAvailable() ? step->hasWork( jawPair ) : Workflow::IWorkflowState::Work{};
}

void PlaceAttachmentsPlugin::placeForRun_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    // new attempt clears what last one failed with
    const auto progressHolder = startProgressHolding_();
    MR::Expected<void> placed;
    {
        // as button places: depth user set here, one undo for whole run
        SCOPED_HISTORY( _t( "Place attachments automatically" ) );
        placed = Workflow::Attachments::placeByPreset(
            jawPair, AttachmentPresets::currentPreset(), libraries_, snappingSettings_,
            []( const std::shared_ptr<DataModel::Tooth>& tooth, std::shared_ptr<DataModel::Attachment> attachment )
            {
                MR::AppendHistory<SI::HistoryActions::DentalObjectAddRemoveAction>(
                    _t( "Add attachment" ), attachment, MR::ChangeSceneAction::Type::AddObject );
                return DataModel::addAttachment( tooth, std::move( attachment ) );
            } );
    }
    if ( !placed )
        failProgress_( placed.error() );
    collectPlacedAttachments_();
    updateAttachmentsStatus_();
}

void PlaceAttachmentsPlugin::savePresetTable_()
{
    MR::FileParameters params;
    params.fileName = "attachment_preset.csv";
    params.filters = { { s_tr( "Table" ), "*.csv" } };
    params.baseFolder = LastFolderHelper::getLastFolder( cLastFolderHintKey );

    MR::saveFileDialogAsync(
        []( const std::filesystem::path& path )
        {
            if ( path.empty() )
                return;

            const auto table = AttachmentPresets::presetAsTable( AttachmentPresets::currentPreset() );
            std::ofstream file( path, std::ios::binary );
            file << table;
            if ( !file )
            {
                Logs::error( "Preset table: cannot write {}", PathUtils::pathToString( path ) );
                HelpersUI::ImGuiShowModalDialog(
                    { .dialogType = HelpersUI::ModalDialogType::Error,
                      .name = s_tr( "Preset table" ),
                      .texts = { s_tr( "Could not write the table" ) } } );
                return;
            }

            LastFolderHelper::setLastFolder( cLastFolderHintKey, path.parent_path() );
            Logs::info( "Preset table written to {}", PathUtils::pathToString( path ) );
            MR::pushNotification(
                { .text = fmt::format( f_tr( "Preset table saved: {}" ), path.filename().string() ),
                  .type = MR::NotificationType::Info } );
        },
        params );
}

void PlaceAttachmentsPlugin::loadPresetTable_()
{
    MR::FileParameters params;
    params.filters = { { s_tr( "Table" ), "*.csv" } };
    params.baseFolder = LastFolderHelper::getLastFolder( cLastFolderHintKey );

    MR::openFileDialogAsync(
        []( const std::filesystem::path& path )
        {
            if ( path.empty() )
                return;

            std::ifstream file( path, std::ios::binary );
            const std::string table{ std::istreambuf_iterator<char>( file ), std::istreambuf_iterator<char>() };
            if ( !file && !file.eof() )
            {
                Logs::error( "Preset table: cannot read {}", PathUtils::pathToString( path ) );
                HelpersUI::ImGuiShowModalDialog(
                    { .dialogType = HelpersUI::ModalDialogType::Error,
                      .name = s_tr( "Preset table" ),
                      .texts = { s_tr( "Could not read the table" ) } } );
                return;
            }

            const auto read = AttachmentPresets::presetFromTable( table, AttachmentPresets::currentPreset() );
            if ( !read.problems.empty() )
            {
                for ( const auto& problem : read.problems )
                    Logs::warn( "Preset table: {}", problem );

                HelpersUI::ImGuiShowModalDialog(
                    { .dialogType = HelpersUI::ModalDialogType::Warning,
                      .name = s_tr( "Preset table" ),
                      .texts = read.problems } );
                return;
            }

            // The whole section, so that it goes into the account configuration as it is. The activators
            // come from the preset the table was read against: a table names them and no more.
            AttachmentPresets::Preset preset = AttachmentPresets::currentPreset();
            preset.teeth = read.teeth;

            const auto jsonPath = std::filesystem::path( path ).replace_extension( ".json" );
            std::ofstream json( jsonPath, std::ios::binary );
            json << AttachmentPresets::presetAsConfigJson( preset, 6 );
            if ( !json )
            {
                Logs::error( "Preset table: cannot write {}", PathUtils::pathToString( jsonPath ) );
                HelpersUI::ImGuiShowModalDialog(
                    { .dialogType = HelpersUI::ModalDialogType::Error,
                      .name = s_tr( "Preset table" ),
                      .texts = { s_tr( "Could not write the rules" ) } } );
                return;
            }

            LastFolderHelper::setLastFolder( cLastFolderHintKey, path.parent_path() );
            Logs::info( "Preset rules written to {}", PathUtils::pathToString( jsonPath ) );

            // The whole path, since the file is the point of the run and has to be found afterwards.
            HelpersUI::ImGuiShowModalDialog(
                { .dialogType = HelpersUI::ModalDialogType::YesNo,
                  .name = s_tr( "Preset table" ),
                  .texts =
                      { fmt::format( f_tr( "Rules of {} teeth written to" ), read.teeth.size() ),
                        PathUtils::pathToString( jsonPath ) },
                  .okYesCallback = [jsonPath]() { Platform::openFolderInFileExplorer( jsonPath.parent_path() ); },
                  .yesButtonName = s_tr( "Open the folder" ),
                  .noButtonName = s_tr( "Close" ) } );
        },
        params );
}

void PlaceAttachmentsPlugin::drawAutoPlacementInspection_()
{
    if ( !selectedAttachment_ || !selectedAttachment_->isPlacedAutomatically() )
        return;

    const std::string& placedBy = selectedAttachment_->getAutoActivator();
    const auto& preset = AttachmentPresets::currentPreset();
    const auto* tooth = dynamic_cast<const DataModel::Tooth*>( selectedAttachment_->parent() );
    if ( !tooth )
        return;

    const auto& jawPair = DataModel::getActiveJawPair();
    const auto movement = TeethTransforms::getToothDeltaTransform(
        jawPair, tooth->getToothID(), TeethTransforms::ToothTransformDeltaMode::InitialToFinal );

    // The rule that put this attachment here, read against the movement planned today. A setup edited
    // afterwards breaks it in one of two ways: the rule stops holding, or it still holds but an earlier
    // priority of the same tooth holds too and takes the tooth.
    const auto explanation = AttachmentPresets::explainChoice( preset, tooth->getToothID(), movement, placedBy );
    const bool ruleBroken = !explanation.empty() && explanation.front().holds && !*explanation.front().holds;
    const bool outranked =
        !ruleBroken && AttachmentPresets::chooseActivator( preset, tooth->getToothID(), movement ) != placedBy;

    // Checkbox and what stands beside it are one line, so the text is written in the size the checkbox
    // carries rather than in the one of the dialog
    HelpersUI::WithStyle conditionsStyle( SI::UI::cCheckboxStyle );

    int conditionIndex = 0;
    for ( const auto& line : explanation )
    {
        const bool headline = &line == &explanation.front();
        // A condition wears a checkbox nothing can press: ticked is what the movement clears.
        if ( line.holds && !headline )
        {
            bool holds = *line.holds;
            ImGui::BeginDisabled();
            SI::UI::checkbox( fmt::format( "##autoPlacementCondition{}", conditionIndex++ ).c_str(), &holds );
            ImGui::EndDisabled();
            ImGui::SameLine();
        }
        ImGui::TextWrapped( "%s", line.text.c_str() );

        // Right under what put the attachment here, and before the conditions that say which one broke.
        if ( headline && ( ruleBroken || outranked ) )
        {
            ImGui::PushStyleColor( ImGuiCol_Text, ImVec4( 0.886f, 0.267f, 0.267f, 1.f ) );
            ImGui::TextWrapped(
                "%s",
                ruleBroken ? _tr( "The rules of the preset are no longer met" )
                           : _tr( "An earlier priority of the preset now takes this tooth" ) );
            ImGui::PopStyleColor();
        }
    }

    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "The movement is read as it is planned now, not as it was when the attachment was placed." ) );
}

void PlaceAttachmentsPlugin::refreshProblems_()
{
    problems_ =
        AttachmentsCorrectness::check( DataModel::getActiveJawPair(), AttachmentsCorrectness::sessionCheckSettings() );
    problemsStale_ = false;
    applyProblemColors_();
}

void PlaceAttachmentsPlugin::runCorrectnessCheck_()
{
    refreshProblems_();

    HelpersUI::ImGuiShowModalDialog( {
        .dialogType = problems_.empty() ? HelpersUI::ModalDialogType::Info : HelpersUI::ModalDialogType::Warning,
        .name = s_tr( "Attachments Check" ),
        .texts = problems_.empty() ? std::vector<std::string>{ s_tr( "No problems found." ) }
                                   : AttachmentsCorrectness::problemLines( problems_ ),
    } );
}

void PlaceAttachmentsPlugin::recheckPartnerLeftWithoutProblems_(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<DataModel::Attachment>& partner,
    const AttachmentsCorrectness::CheckSettings& settings )
{
    // In first-problem-only mode the pair with the rechecked one settled the partner, the rest of it was never searched
    if ( sAnyProblemInvolves( problems_, partner ) )
        return;

    const auto found = AttachmentsCorrectness::checkAttachment( jawPair, partner, settings );
    problems_.insert( problems_.end(), found.begin(), found.end() );
}

void PlaceAttachmentsPlugin::recheckAttachment_( const std::shared_ptr<DataModel::Attachment>& attachment )
{
    if ( !attachment || !DataModel::checkCaseOpened() )
        return;

    const std::vector<std::shared_ptr<DataModel::Attachment>> partners = sPartnersInProblems( problems_, attachment );
    std::erase_if(
        problems_, [&attachment]( const AttachmentsCorrectness::Problem& problem )
        { return sProblemInvolves( problem, attachment ); } );

    const std::shared_ptr<DataModel::JawPair> jawPair = DataModel::getActiveJawPair();
    const AttachmentsCorrectness::CheckSettings settings = AttachmentsCorrectness::sessionCheckSettings();
    const auto found = AttachmentsCorrectness::checkAttachment( jawPair, attachment, settings );
    problems_.insert( problems_.end(), found.begin(), found.end() );

    for ( const auto& partner : partners )
        recheckPartnerLeftWithoutProblems_( jawPair, partner, settings );

    problemsStale_ = true;
    applyProblemColors_();

    if ( !found.empty() )
        MR::pushNotification( { .text = found.front().text, .type = MR::NotificationType::Warning } );
}

void PlaceAttachmentsPlugin::applyProblemColors_()
{
    AttachmentProblemsHighlight::instance().show( DataModel::getActiveJawPair(), problems_ );
}

void PlaceAttachmentsPlugin::searchLibraryAndShapeFromSelected_()
{
    if ( selectedAttachment_ )
    {
        if ( currentAttachmentLib_ &&
             currentAttachmentLib_->getLibraryName() == selectedAttachment_->getLibraryName() &&
             currentAttachmentShape_ && currentAttachmentShape_->getShapeName() == selectedAttachment_->getShapeName() )
        {
            // already correct
            return;
        }

        currentAttachmentLib_ = nullptr;
        currentAttachmentShape_ = nullptr;
        for ( const auto& lib : libraries_ )
        {
            if ( selectedAttachment_->getLibraryName() == lib->getLibraryName() )
            {
                for ( const auto& shape : lib->getShapes() )
                {
                    if ( selectedAttachment_->getShapeName() == shape->getShapeName() )
                    {
                        currentAttachmentLib_ = lib;
                        currentAttachmentShape_ = shape;
                        return;
                    }
                }
            }
        }
    }
}

void PlaceAttachmentsPlugin::drawDialogContent_( ImGuiContext* )
{
    const std::string editingDisableReason = attachmentEditingDisableReason_();

    // Every frame, not only on the tab that lists them: the other tabs count what is left.
    updateAttachmentsStatus_();

    // Lite interface is the simple tab and nothing else: no bar, and nothing to switch to
    if ( !isFullInterface_() )
    {
        drawPlacementTab_( editingDisableReason, false );
        return;
    }

    const std::string placementTab = s_tr( "Placement" );
    const std::string placedTab = s_tr( "All attachments" );
    const std::string advancedTab = s_tr( "Advanced" );
    const std::string checksTab = s_tr( "Checks" );
    if ( !SI::UI::beginTabBar( "##PlaceAttachmentsTabs", { placementTab, placedTab, advancedTab, checksTab } ) )
        return;

    const auto drawTab = [this]( const TabType tab, const char* label, auto&& body )
    {
        const bool ordered = orderedTab_ == tab;
        if ( SI::UI::beginTabItem( label, nullptr, ordered ? ImGuiTabItemFlags_SetSelected : 0 ) )
        {
            if ( ordered )
                orderedTab_.reset();
            body();
            SI::UI::endTabItem();
        }
    };

    drawTab( TabType::Placement, placementTab.c_str(), [&] { drawPlacementTab_( editingDisableReason, false ); } );
    drawTab( TabType::Placed, placedTab.c_str(), [&] { drawPlacedAttachmentsTab_( editingDisableReason ); } );
    drawTab( TabType::Advanced, advancedTab.c_str(), [&] { drawPlacementTab_( editingDisableReason, true ); } );
    drawTab( TabType::Checks, checksTab.c_str(), [&] { drawChecksTab_(); } );

    SI::UI::endTabBar();
}

void PlaceAttachmentsPlugin::drawPlacementTab_( const std::string& editingDisableReason, const bool advanced )
{
    // Across the dialog and only as tall as the text, the way the buttons further down are drawn: at a
    // fixed width these labels are clipped, and in Russian all three of them are.
    const MR::Vector2f wideButtonSize{ ImGuiHelpers::calcItemWidth( 1 ), 0.f };

    const bool isLoadLibraryEnabled =
        advanced && MLHelpers::getConfig<bool, "technical.Plugins.PlaceAttachmentsPlugin.ShowLoadLibraryButton">();
    const auto loadLibraryLabel = s_tr( "Load library" ) + "##PlaceAttachmentsPlugin";
    if ( isLoadLibraryEnabled &&
         SI::UI::button( SI::UI::ButtonType::Tertiary, loadLibraryLabel.c_str(), wideButtonSize ) )
    {
        MR::FileParameters params;
        params.filters = { { s_tr( "Archived attachments library" ), "*.zip" } };
        params.baseFolder = LastFolderHelper::getLastFolder( cLastFolderHintKey );

        MR::openFileDialogAsync(
            [this]( const std::filesystem::path& file )
            {
                if ( file.empty() )
                    return;
                auto loaded = Libraries::LibrariesAttachments::collectZipAttachmentLibraries( file );
                std::erase_if( loaded, []( const auto& lib ) { return lib->getShapes().empty(); } );
                if ( loaded.empty() )
                {
                    Logs::error( "No attachments library read from {}", PathUtils::pathToString( file ) );
                    HelpersUI::ImGuiShowModalDialog(
                        { .dialogType = HelpersUI::ModalDialogType::Error,
                          .name = s_tr( "Load library" ),
                          .texts = {
                              s_tr( "The file holds no attachments library." ),
                              PathUtils::pathToString( file.filename() ) } } );
                    return;
                }

                // listed in the manager too, so it outlives a reopening of the tool
                Libraries::LibrariesAttachments::instance().addFromDisk( file );
                for ( auto& lib : loaded )
                    Libraries::LibrariesAttachments::addLibraryWithOverrideIfNameExists( lib, libraries_ );

                // We may have just deleted currently selected shape - drop such selection
                if ( currentAttachmentLib_ &&
                     std::find( libraries_.begin(), libraries_.end(), currentAttachmentLib_ ) == libraries_.end() )
                {
                    attachProposalGfx_->setMesh( nullptr );
                    currentAttachmentLib_ = nullptr;
                    currentAttachmentShape_ = nullptr;
                }

                // if selection is empty select any
                if ( !currentAttachmentLib_ && !libraries_.empty() )
                {
                    currentAttachmentLib_ = libraries_.front();
                    currentAttachmentShape_ = currentAttachmentLib_->getShapes().front();
                    defaultScaling_ = MR::Vector3f::diagonal( 1.f );
                    updateProposalGfx_();
                }

                // Also it makes sense to drop any selected attachment
                clearAttachmentSelection_();

                LastFolderHelper::setLastFolder( cLastFolderHintKey, file.parent_path() );
            },
            params );
    }

    // What the mouse does with a shape, under the info mark: said in the dialog it would appear only
    // while the tool is on and push everything below it down
    SI::UI::separatorWithInfo(
        _tr( "Pick a shape, press Place Attachment and click LMB on the tooth to place it." ),
        _tr( "Attachment shape" ) );

    auto itemTxt = []( const DataModel::AttachmentShape& shape, const DataModel::AttachmentsLibrary& lib )
    {
        // With invisible marker if user loaded same shapes manually several times.
        // Probably we should not allow it. But such marker seems to be a good idea.
        return shape.getShapeName() + "/" + lib.getLibraryName() + "##" + std::to_string( (std::intptr_t)&shape );
    };

    if ( ImGui::BeginListBox( "##attachments_list_box", { -FLT_MIN, 0.f } ) )
    {
        for ( const auto& lib : libraries_ )
        {
            for ( const auto& shape : lib->getShapes() )
            {
                const bool isSelected = ( shape == currentAttachmentShape_ && lib == currentAttachmentLib_ );

                if ( isSelected )
                {
                    ImGui::PushStyleColor( ImGuiCol_Header, ImGui::GetStyle().Colors[ImGuiCol_ButtonActive] );
                }

                const std::string itemStr = itemTxt( *shape, *lib );
                if ( ImGui::Selectable( itemStr.c_str(), isSelected ) )
                {
                    clearAttachmentSelection_();
                    currentAttachmentShape_ = shape;
                    currentAttachmentLib_ = lib;
                    defaultScaling_ = MR::Vector3f::diagonal( 1.f );
                    updateProposalGfx_();
                }

                if ( isSelected )
                {
                    ImGui::PopStyleColor();
                }
            }
        }

        ImGui::EndListBox();
    }

    if ( advanced && SI::UI::checkbox( _tr( "Use last scale" ), &useScaleOfPreviousSelectedForInitialPlacement_ ) )
    {
        if ( useScaleOfPreviousSelectedForInitialPlacement_ )
        {
            if ( selectedAttachment_ )
            {
                defaultScaling_ = computeAttachmentScaling_( *selectedAttachment_ );
            }
        }
        else
        {
            defaultScaling_ = MR::Vector3f::diagonal( 1.f );
        }
    }

    // Paired in one row: placing and clearing are the two ends of the same job.
    const MR::Vector2f halfButtonSize{ ImGuiHelpers::calcItemWidth( 2 ), 0.f };
    const auto placeAttachmentLabel = s_tr( "Place Attachment" ) + "##PlaceAttachmentsPlugin";
    const std::string placeDisableReason =
        currentAttachmentShape_ ? editingDisableReason : s_tr( "Choose a shape in the list above" );
    if ( SI::UI::pushButton(
             SI::UI::ButtonType::Tertiary, placeAttachmentLabel.c_str(), halfButtonSize, addMode_,
             _tr( "Pick a shape, press Place Attachment and click LMB on the tooth to place it." ),
             placeDisableReason.empty() ? nullptr : placeDisableReason.c_str() ) )
    {
        // maybe smth needs to be done on click
    }

    ImGui::SameLine();
    const auto deleteAllLabel = s_tr( "Delete All" ) + "##PlaceAttachmentsPlugin";
    const std::string deleteAllDisableReason =
        placedAttachments_.empty() ? s_tr( "No attachments to delete" ) : editingDisableReason;
    if ( SI::UI::button(
             SI::UI::ButtonType::Destructive, deleteAllLabel.c_str(), halfButtonSize,
             _tr( "Delete every attachment of this setup, on every stage" ),
             deleteAllDisableReason.empty() ? nullptr : deleteAllDisableReason.c_str() ) )
    {
        // Asked for, not taken back: undo covers it, but a jaw of attachments is a long click to lose.
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::YesNo,
              .name = s_tr( "Delete All Attachments" ),
              .texts = { fmt::format( f_tr( "Delete all {} attachments of this setup?" ), placedAttachments_.size() ) },
              .okYesCallback = [this]() { deleteAllAttachments_(); },
              .noButtonName = _t( "Cancel" ) } );
    }

    if ( advanced )
    {
        SI::UI::checkbox( _tr( "Skip teeth that already have attachments" ), &skipTeethWithAnyAttachment_ );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Off, a tooth placed by hand can still receive what the preset asks for, since several "
                 "attachments on one tooth are allowed." ) );
    }

    const auto autoPlaceLabel = s_tr( "Automatically Place Attachments" ) + "##PlaceAttachmentsPlugin";
    // Main as a tool of its own, but without stars: automatic placement reads preset and planned
    // movement, and ai_stars would promise AI where there is none
    if ( SI::UI::button(
             SI::UI::ButtonType::Main, autoPlaceLabel.c_str(), wideButtonSize,
             _tr( "Place an attachment on every tooth the preset asks for, by its planned movement. A tooth "
                  "already carrying such an attachment is skipped." ),
             editingDisableReason.empty() ? nullptr : editingDisableReason.c_str() ) )
    {
        placeAutomatically_();
    }

    if ( advanced )
        drawPlacementAndDisplaySettings_();

    drawCorrectnessControls_();
}

void PlaceAttachmentsPlugin::applyChosenSnapDepth_()
{
    // within the limits of the configuration read now: it may be another account's since the depth was chosen
    const float least = cSnapDepthMinPercent / 100.f;
    const float most = sSnapDepthLimit( snappingSettings_ );
    if ( chosenAdditiveSnapDepth_ )
        snappingSettings_.additiveVolumeDiveInQuotient = std::clamp( *chosenAdditiveSnapDepth_, least, most );
    if ( chosenSubtractiveSnapDepth_ )
        snappingSettings_.subtractiveVolumeDiveInQuotient = std::clamp( *chosenSubtractiveSnapDepth_, least, most );
}

// The two sections the simple tab does without: how an attachment snaps as it is placed, and what the
// scene shows of the attachments already there
void PlaceAttachmentsPlugin::drawPlacementAndDisplaySettings_()
{
    SI::UI::sectionHeaderInline( _tr( "Placement settings" ) );
    SI::UI::checkbox( _tr( "Auto snap attachment to tooth" ), &autoSnapOnMrsMove_ );

    // How deep every snap to come presses an additive and a subtractive attachment into the tooth. Not under the
    // checkbox above: that one is about the snap after a move alone, a click and the automatic placement snap anyway
    {
        const std::string depthDisableReason = snappingSettings_.useVolumeDiveIn
            ? std::string()
            : s_tr( "A snap does not press the attachment into the tooth in this configuration." );
        const std::string additiveLabel = s_tr( "Snap depth, additive" ) + "##PlaceAttachmentsPlugin";
        const std::string subtractiveLabel = s_tr( "Snap depth, subtractive" ) + "##PlaceAttachmentsPlugin";
        // both sliders take the row less the wider of the two captions: one width, and a caption that fits beside
        // its slider whatever the language
        const float slidersWidth = -SI::UI::sliderCaptionWidth( { additiveLabel, subtractiveLabel } );
        const auto depthSlider = [&]( const std::string& label, const std::string& tooltip, const float current,
                                      std::optional<float>& chosen )
        {
            const auto hoverability = ImGuiHelpers::setItemHoverabilityAndEnablement( tooltip, depthDisableReason );
            float depthPercent = current * 100.f;
            const float maxPercent = sSnapDepthLimit( snappingSettings_ ) * 100.f;
            ImGui::SetNextItemWidth( slidersWidth );
            if ( SI::UI::slider( label.c_str(), depthPercent, cSnapDepthMinPercent, maxPercent, "%.0f%%" ) )
            {
                chosen = depthPercent / 100.f;
                applyChosenSnapDepth_();
            }
        };
        depthSlider(
            additiveLabel,
            s_tr(
                "The share of an additive attachment's volume a snap leaves inside the tooth. It applies to every "
                "attachment placed, moved with auto snap on, or switched to additive from now on; the others stay "
                "as they are." ),
            snappingSettings_.additiveVolumeDiveInQuotient, chosenAdditiveSnapDepth_ );
        depthSlider(
            subtractiveLabel,
            s_tr(
                "The share of a subtractive attachment's volume a snap leaves inside the tooth. It applies to every "
                "attachment placed, moved with auto snap on, or switched to subtractive from now on; the others stay "
                "as they are." ),
            snappingSettings_.subtractiveVolumeDiveInQuotient, chosenSubtractiveSnapDepth_ );
    }

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        ImGui::BeginDisabled( !autoSnapOnMrsMove_ );
        SI::UI::checkbox(
            _tr( "Enforce snap to nearest if no direct" ),
            &snappingSettings_.forceNearestPointIfNoDirectionRayIntersection );
        ImGui::EndDisabled();

        const MR::Vector2f halfWidth{ ImGuiHelpers::calcItemWidth( 2 ), 0.f };
        const auto savePresetLabel = s_tr( "Save presets" ) + "##PlaceAttachmentsPlugin";
        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, savePresetLabel.c_str(), halfWidth,
                 _tr( "Save the automatic placement presets as a table, to be read and edited by the customer "
                      "whose configuration they belong to." ) ) )
        {
            savePresetTable_();
        }

        ImGui::SameLine();
        const auto loadPresetLabel = s_tr( "Load presets" ) + "##PlaceAttachmentsPlugin";
        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, loadPresetLabel.c_str(), halfWidth,
                 _tr( "Load an edited table of the automatic placement presets and write the rules as the JSON "
                      "of a configuration, to be put into the AutoPlacement section of that account." ) ) )
        {
            loadPresetTable_();
        }
    }

    // In context: what the scene shows, not the monitor the About dialog reports on.
    SI::UI::sectionHeaderInline( _tr( "Attachments dialog", "Display" ) );
    drawCorrectedAttachmentsControls_();
}

void PlaceAttachmentsPlugin::drawChecksTab_()
{
    // Taken from the session only between edits: a slider being dragged keeps its own value until let go
    if ( !ImGui::IsAnyItemActive() )
        editedCheckSettings_ = AttachmentsCorrectness::sessionCheckSettings();
    auto& settings = editedCheckSettings_;

    SI::UI::sectionHeaderInline( _tr( "Problems to report" ) );
    bool changed = sCheckStagesCombo( settings.checkAllStages );
    changed |= sCheckProblemsCombo( settings.checkAllProblems );

    const std::string gumDistanceLabel = s_tr( "Distance to the gingiva" ) + "##PlaceAttachmentsChecks";
    const std::string neighborDistanceLabel = s_tr( "Distance to a neighbor" ) + "##PlaceAttachmentsChecks";
    const float slidersWidth = -SI::UI::sliderCaptionWidth( { gumDistanceLabel, neighborDistanceLabel } );
    for ( const DataModel::AttachmentCheck check : DataModel::cAttachmentChecks )
    {
        bool checkOn = settings.isOn( check );
        if ( sCheckCheckbox( sCheckLabel( check ).c_str(), sCheckTooltip( check ).c_str(), checkOn ) )
        {
            settings.setOn( check, checkOn );
            changed = true;
        }
        if ( check == DataModel::AttachmentCheck::CloseToGum )
        {
            changed |= sCheckDistanceSlider( gumDistanceLabel, slidersWidth, checkOn, settings.closeToGumDistance );
            SI::UI::hintText( _tr(
                "The gingiva is checked on the current stage only: rebuilding it for every stage takes too long." ) );
        }
        else if ( check == DataModel::AttachmentCheck::CloseToNeighbor )
            changed |=
                sCheckDistanceSlider( neighborDistanceLabel, slidersWidth, checkOn, settings.closeToNeighborDistance );
    }

    if ( changed )
        AttachmentsCorrectness::setSessionCheckSettings( settings );

    SI::UI::sectionHeaderInline( _tr( "Attachments dialog", "Display" ) );
    if ( auto collisionsPlugin = AttachmentCollisionsPlugin::instance() )
    {
        bool on = collisionsPlugin->isEnabled();
        if ( SI::UI::checkbox( _tr( "Show collisions" ), &on ) )
        {
            collisionsPlugin->enable( on );
        }
    }
    drawProblemHighlightCombo_();
}

void PlaceAttachmentsPlugin::drawProblemHighlightCombo_()
{
    const std::vector<std::string> highlightModes = {
        s_tr( "Fill and outline" ),
        s_tr( "Fill only" ),
        s_tr( "Outline only" ),
        s_tr( "Off" ),
    };
    AttachmentProblemsHighlight& highlight = AttachmentProblemsHighlight::instance();
    int mode = static_cast<int>( highlight.look() );
    if ( SI::UI::combo( _tr( "Problem highlight" ), &mode, highlightModes ) )
        highlight.setLook( static_cast<AttachmentProblemsHighlight::Look>( mode ) );

    const std::vector<std::string> visibilityModes = {
        s_tr( "While the Attachments tool is open" ),
        s_tr( "Always, even with the tool closed" ),
    };
    int visibility = static_cast<int>( highlight.visibility() );
    if ( SI::UI::combo( _tr( "Show the highlight" ), &visibility, visibilityModes ) )
        highlight.setVisibility( static_cast<AttachmentProblemsHighlight::Visibility>( visibility ) );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "With the tool closed, the attachments are checked again as the stage, the teeth or the attachments "
             "change, with the settings of the Checks tab." ) );
}

void PlaceAttachmentsPlugin::drawSelectedAttachmentSection_( const std::string& editingDisableReason )
{
    SI::UI::sectionHeaderInline( _tr( "Selected attachment" ) );

    if ( !selectedAttachment_ )
    {
        ImGui::Text( "%s", _tr( "No selection" ) );
        return;
    }

    const MR::Vector3f scalingVec = computeAttachmentScaling_( *selectedAttachment_ );
    SI::UI::note(
        fmt::format(
            "{}: {}, {}: {{{:.1f}; {:.1f}; {:.1f}}}", _tr( "Shape" ), selectedAttachment_->getShapeName(),
            _tr( "Scaling" ), scalingVec.x, scalingVec.y, scalingVec.z ) );

    ImGui::BeginDisabled( !editingDisableReason.empty() );
    drawVolumeModifierChoice_();
#ifndef VIEWER_ONLY
    drawStagesAdjust_();
#endif
    ImGui::EndDisabled();
    if ( !editingDisableReason.empty() )
        ImGuiHelpers::setDisabledTooltipIfHovered( editingDisableReason.c_str() );

    drawAutoPlacementInspection_();
}

void PlaceAttachmentsPlugin::drawPlacedAttachmentsTab_( const std::string& editingDisableReason )
{
    if ( placedAttachments_.empty() )
        ImGui::Text( "%s", _tr( "This setup carries no attachments yet" ) );
    else
        drawPlacedAttachmentsList_();
    drawAttachmentChecksPopup_();

    drawSelectedAttachmentSection_( editingDisableReason );
}

void PlaceAttachmentsPlugin::forgetAttachments_()
{
    const size_t sizeBefore = placedAttachments_.size();
    placedAttachments_.erase(
        std::remove_if(
            placedAttachments_.begin(), placedAttachments_.end(),
            []( const PlacedAttachmentData& data )
            {
                auto a = data.attachment.lock();
                return !a || !a->parent();
            } ),
        placedAttachments_.end() );

    if ( placedAttachments_.size() == sizeBefore )
        return;

    std::erase_if(
        problems_,
        []( const AttachmentsCorrectness::Problem& problem )
        {
            const auto a = problem.attachment.lock();
            if ( !a || !a->parent() )
                return true;
            const auto other = problem.otherAttachment.lock();
            if ( !other )
            {
                const std::weak_ptr<DataModel::Attachment> empty;
                return empty.owner_before( problem.otherAttachment ) || problem.otherAttachment.owner_before( empty );
            }
            return !other->parent();
        } );
    applyProblemColors_();
}

void PlaceAttachmentsPlugin::rememberAttachments_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    const auto teeth = DataModel::getTeeth( jawPair );
    for ( const auto& tooth : teeth )
    {
        const auto attachments = DataModel::getAttachments( tooth );
        for ( const auto& attachment : attachments )
        {
            if ( !attachment )
                continue;

            bool alreadyExists = false;
            for ( const PlacedAttachmentData& data : placedAttachments_ )
            {
                if ( auto a = data.attachment.lock(); a == attachment )
                {
                    alreadyExists = true;
                    break;
                }
            }

            if ( !alreadyExists )
            {
                PlacedAttachmentData attachmentData;
                attachmentData.tid = tooth.id();
                attachmentData.attachment = attachment;
                placedAttachments_.emplace_back( std::move( attachmentData ) );
            }
        }
    }
}

void PlaceAttachmentsPlugin::updateAttachmentsStatus_()
{
    forgetAttachments_();
    rememberAttachments_();
}

void PlaceAttachmentsPlugin::drawPlacedAttachmentsList_()
{
    if ( placedAttachments_.empty() )
        return;

    SI::UI::note(
        fmt::format(
            "{}: {{{:.1f}; {:.1f}; {:.1f}}}", _tr( "Default scaling" ), defaultScaling_.x, defaultScaling_.y,
            defaultScaling_.z ) );

    if ( problemsStale_ )
        SI::UI::hintText( _tr( "Problems may be outdated, run Check Correctness." ) );

    // The ground is the plate of the table, one for every row, so no row paints one of its own
    constexpr ImGuiTableFlags cTableFlags =
        ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY;
    const ImVec2 tableSize{ 0.f, 180.f * MR::UI::scale() };

    // the borders, the ground and the padding of a table of a dialog
    HelpersUI::WithStyle tableStyle( SI::UI::cDialogTableStyle );
    const float headerHeight = ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2.f;
    if ( SI::UI::beginDialogTable( "##PlacedAttachmentsTable", 6, cTableFlags, tableSize, headerHeight ) )
    {
        ImGui::TableSetupScrollFreeze( 0, 1 );
        ImGui::TableSetupColumn( _tr( "Tooth" ), ImGuiTableColumnFlags_WidthFixed );
        ImGui::TableSetupColumn( _tr( "Shape" ) );
        ImGui::TableSetupColumn( _tr( "Stages" ), ImGuiTableColumnFlags_WidthFixed );
        ImGui::TableSetupColumn( _tr( "Problem" ) );
        // The icon buttons draw themselves without submitting a size, so their columns cannot auto-fit them.
        ImGui::TableSetupColumn( "##checks", ImGuiTableColumnFlags_WidthFixed, sCopyButtonSize() );
        ImGui::TableSetupColumn( "##copy", ImGuiTableColumnFlags_WidthFixed, sCopyButtonSize() );
        ImGui::TableHeadersRow();

        // what a cell writes is quieter than the header
        ImGui::PushStyleColor( ImGuiCol_Text, SI::UI::styleColor( SI::UI::cDialogTableStyle, "LabelColor" ) );

        PlacedAttachmentsRowAction action;
        std::map<int, int> rowsOfTooth; // fdi -> how many of its attachments the table has drawn
        for ( const auto& attachmentData : placedAttachments_ )
            drawPlacedAttachmentRow_( attachmentData, action, ++rowsOfTooth[attachmentData.tid.fdi()] );

        ImGui::PopStyleColor();
        SI::UI::endDialogTable();
        scrollToSelectedRow_ = false;

        if ( action.toSelect )
            selectPlacedAttachment_( action.toSelect );
        if ( action.toCopy )
            prepareCopyOfAttachment_( action.toCopy );
    }

    SI::UI::checkbox( _tr( "Select and change stage on click" ), &selectAndChangeStageOnClick_ );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Clicking a row selects the attachment and, if it is hidden on the active stage, switches to a "
             "stage where it is shown." ) );

    SI::UI::checkbox( _tr( "Show only attachments with problems" ), &showOnlyProblemAttachments_ );

    {
        const float buttonWidth = ImGuiHelpers::calcItemWidth( 2 );

        const std::string applySelectedScalingError =
            !selectedPlacedAttachment_.lock() ? s_tr( "No attachment selected in the list." ) : std::string{};
        const auto applySelectedLabel = s_tr( "Apply Selected Scaling" ) + "##PlaceAttachmentsPlugin";
        if ( auto enablement = ImGuiHelpers::setItemEnablement( applySelectedScalingError );
             SI::UI::button( SI::UI::ButtonType::Option, applySelectedLabel.c_str(), { buttonWidth, 0.f } ) )
        {
            auto selectedAttachment = selectedPlacedAttachment_.lock();
            if ( selectedAttachment )
            {
                defaultScaling_ = computeAttachmentScaling_( *selectedAttachment );
                selectedPlacedAttachment_.reset();
            }
        }
        if ( applySelectedScalingError.empty() )
            ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Apply scaling of the selected attachment in the list." ) );

        ImGui::SameLine();

        const auto applyIdentityLabel = s_tr( "Apply Identity Scaling" ) + "##PlaceAttachmentsPlugin";
        if ( SI::UI::button( SI::UI::ButtonType::Option, applyIdentityLabel.c_str(), { buttonWidth, 0.f } ) )
        {
            defaultScaling_ = MR::Vector3f::diagonal( 1.f );
        }
    }
}

void PlaceAttachmentsPlugin::drawPlacedAttachmentRow_(
    const PlacedAttachmentData& attachmentData, PlacedAttachmentsRowAction& action, const int ordinal )
{
    auto attachment = attachmentData.attachment.lock();
    if ( !attachment || !attachment->parent() )
        return;

    const std::string problemText = sProblemCellText( attachment, problems_ );
    if ( showOnlyProblemAttachments_ && problemText.empty() )
        return;

    ImGui::PushID( attachment.get() );
    // PushID tells the rows apart for ImGui, but the test engine knows a button by its label, and every
    // row names its buttons alike. A group per row gives each of them an address of its own - by the
    // tooth and, since a tooth may carry several attachments, by which of them this is.
    const MR::UI::TestEngine::TreeGuard rowGroup( fmt::format( "{} #{}", toString( attachmentData.tid ), ordinal ) );
    ImGui::TableNextRow();
    ImGui::TableNextColumn();

    const auto selectedAttachment = selectedPlacedAttachment_.lock();
    const bool isSelected = ( selectedAttachment && attachment == selectedAttachment );

    if ( SI::UI::dialogTableRowSelectable( toString( attachmentData.tid ).c_str(), isSelected ) )
    {
        selectedPlacedAttachment_ = attachment;
        if ( selectAndChangeStageOnClick_ )
            action.toSelect = attachment;
    }
    if ( isSelected && scrollToSelectedRow_ )
        ImGui::SetScrollHereY( 0.5f );

    ImGui::TableNextColumn();
    ImGuiHelpers::tableCellText( attachment->getShapeName() );
    if ( attachment->isPlacedAutomatically() )
        ImGuiHelpers::setEnabledTooltipIfHovered(
            fmt::format(
                f_tr( "Placed automatically, by the preset rule \"{}\"" ),
                AttachmentPresets::activatorName( AttachmentPresets::currentPreset(), attachment->getAutoActivator() ) )
                .c_str() );

    ImGui::TableNextColumn();
    const auto& range = attachment->getAvailabilityRange();
    ImGuiHelpers::tableCellText(
        SI::UI::stageRangeToString( range.stageStart, range.stageEnd, attachmentData.tid.jawType() ) );

    ImGui::TableNextColumn();
    if ( problemText.empty() )
        ImGui::TextDisabled( "-" );
    else
        sTableCellTextColored(
            ImVec4( 1.f, 0.3f, 0.3f, 1.f ), problemText, sProblemsOfAttachment( attachment, problems_ ) );

    ImGui::TableNextColumn();
    drawAttachmentChecksButton_( attachment );

    ImGui::TableNextColumn();
    const float copyButtonSize = sCopyButtonSize();
    const std::string editingDisableReason = attachmentEditingDisableReason_();
    ImGui::BeginDisabled( !editingDisableReason.empty() );
    {
        // An icon inside a table cell: the flat style instead of the dialog button frame
        HelpersUI::WithStyle iconButtonStyle( "FlatIconButton" );
        if ( ImGuiHelpers::buttonIconicSvg(
                 SI::UI::cCopyIcon, { copyButtonSize, copyButtonSize }, "##CloneAttachment",
                 { copyButtonSize, copyButtonSize },
                 _tr( "Place the same attachment - shape, scale, volume type, availability range and checks - by "
                      "one click." ) ) )
        {
            action.toCopy = attachment;
        }
    }
    ImGui::EndDisabled();
    if ( !editingDisableReason.empty() )
        ImGuiHelpers::setDisabledTooltipIfHovered( editingDisableReason.c_str() );

    ImGui::PopID();
}

void PlaceAttachmentsPlugin::drawAttachmentChecksButton_( const std::shared_ptr<DataModel::Attachment>& attachment )
{
    const DataModel::AttachmentCheckExceptions& exceptions = attachment->getCheckExceptions();
    const float buttonSize = sCopyButtonSize();
    const char* buttonStyle = sChecksButtonStyle( exceptions );
    bool clicked = false;
    {
        // An icon inside a table cell: the flat style instead of the dialog button frame
        HelpersUI::WithStyle iconButtonStyle( buttonStyle );
        clicked = ImGuiHelpers::buttonIconicSvg(
            exceptions.noChecks() ? SI::UI::cAttachmentChecksOffIcon : SI::UI::cAttachmentChecksIcon,
            { buttonSize, buttonSize }, "##AttachmentChecks", { buttonSize, buttonSize },
            { .tooltip = sChecksButtonTooltip( exceptions ).c_str(),
              .iconColor = SI::UI::styleColor( buttonStyle, HelpersUI::Style::iconColorKey ) } );
    }
    if ( clicked )
    {
        checksPopupAttachment_ = attachment;
        openChecksPopup_ = true;
    }
}

void PlaceAttachmentsPlugin::drawAttachmentChecksPopup_()
{
    // Opened and drawn outside the table: its style stays out of the popup, and a row filtered away keeps it open
    constexpr char cPopupId[] = "##AttachmentChecksPopup";
    if ( openChecksPopup_ )
    {
        ImGui::OpenPopup( cPopupId );
        openChecksPopup_ = false;
    }
    if ( !ImGui::BeginPopup( cPopupId ) )
        return;

    // the history keeps an attachment that undo took away alive, so being alive is not enough
    const auto attachment = checksPopupAttachment_.lock();
    const bool attachmentPlaced = attachment &&
        std::ranges::any_of( placedAttachments_, [&attachment]( const PlacedAttachmentData& placed )
                             { return placed.attachment.lock() == attachment; } );
    if ( attachmentPlaced )
        drawAttachmentChecksPopupContent_( attachment );
    else
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void PlaceAttachmentsPlugin::drawAttachmentChecksPopupHeader_( const DataModel::Attachment& attachment )
{
    ImGui::TextUnformatted(
        fmt::format( f_tr( "Checks of the attachment on tooth {}" ), toString( sAttachmentToothId( attachment ) ) )
            .c_str() );
    ImGui::SameLine();
    SI::UI::infoImageWithTooltip( sAttachmentChecksExplanation().c_str() );

    const float closeButtonWidth = MR::StyleConsts::Modal::exitBtnSize * MR::UI::scale();
    ImGui::SameLine(
        std::max(
            ImGui::GetCursorPosX() + ImGui::GetStyle().ItemSpacing.x,
            ImGui::GetWindowContentRegionMax().x - closeButtonWidth ) );
    ImGui::ModalExitButton();

    SI::UI::hintText(
        fmt::format(
            f_tr( "Attachment type: {} (library {})" ), attachment.getShapeName(), attachment.getLibraryName() ) );
    SI::UI::separator( true );
}

void PlaceAttachmentsPlugin::drawAttachmentChecksPopupContent_(
    const std::shared_ptr<DataModel::Attachment>& attachment )
{
    drawAttachmentChecksPopupHeader_( *attachment );

    const std::string editingDisableReason = attachmentEditingDisableReason_();
    ImGui::BeginDisabled( !editingDisableReason.empty() );
    DataModel::AttachmentCheckExceptions exceptions = attachment->getCheckExceptions();
    bool changed = false;
    bool noChecks = exceptions.noChecks();
    if ( SI::UI::checkbox( _tr( "No checks for this attachment" ), &noChecks ) )
    {
        exceptions.setNoChecks( noChecks );
        changed = true;
    }
    SI::UI::separator( true );

    const AttachmentsCorrectness::CheckSettings settings = AttachmentsCorrectness::sessionCheckSettings();
    ImGui::BeginDisabled( noChecks );
    for ( const DataModel::AttachmentCheck check : DataModel::cAttachmentChecks )
    {
        bool takesPart = !exceptions.isSwitchedOff( check );
        if ( SI::UI::checkbox( sCheckLabel( check ).c_str(), &takesPart ) )
        {
            exceptions.setSwitchedOff( check, !takesPart );
            changed = true;
        }
        if ( !settings.isOn( check ) )
            ImGuiHelpers::setEnabledTooltipIfHovered(
                _tr( "Switched off in the Checks tab: it runs for no attachment until it is switched on there." ) );
    }
    ImGui::EndDisabled();
    SI::UI::separator( true );

    const size_t sameShapeCount = attachmentsOfShape_( attachment ).size();
    const std::string applyLabel =
        fmt::format( f_tr( "Apply to all attachments of this shape ({})" ), sameShapeCount ) +
        "##AttachmentChecksToShape";
    const std::string applyTooltip = fmt::format(
        f_tr( "The same checks for every attachment of the shape \"{}\" of the case." ), attachment->getShapeName() );
    const bool applyToShape =
        SI::UI::button( SI::UI::ButtonType::Option, applyLabel.c_str(), { 0.f, 0.f }, applyTooltip.c_str() );
    ImGui::EndDisabled();
    if ( !editingDisableReason.empty() )
        ImGuiHelpers::setDisabledTooltipIfHovered( editingDisableReason.c_str() );

    if ( changed || applyToShape )
        applyAttachmentChecks_( attachment, exceptions, applyToShape );
}

void PlaceAttachmentsPlugin::applyAttachmentChecks_(
    const std::shared_ptr<DataModel::Attachment>& attachment, const DataModel::AttachmentCheckExceptions& exceptions,
    const bool toWholeShape )
{
    const std::vector<std::shared_ptr<DataModel::Attachment>> targets = toWholeShape
        ? attachmentsOfShape_( attachment )
        : std::vector<std::shared_ptr<DataModel::Attachment>>{ attachment };

    MR::AppendHistory<SI::HistoryActions::AttachmentCheckExceptionsChanged>(
        toWholeShape ? _t( "Apply attachment checks to the shape" ) : _t( "Change attachment checks" ), targets );
    for ( const auto& target : targets )
        target->setCheckExceptions( exceptions );
    Json::StreamWriterBuilder oneLineWriter;
    oneLineWriter["indentation"] = "";
    Logs::info(
        "Attachment checks of {} attachment(s) of shape '{}': {}", targets.size(), attachment->getShapeName(),
        Json::writeString( oneLineWriter, exceptions.toJson() ) );
    DataModel::signal()( Event::Type::AttachmentChecksChanged );
}

std::vector<std::shared_ptr<DataModel::Attachment>> PlaceAttachmentsPlugin::attachmentsOfShape_(
    const std::shared_ptr<DataModel::Attachment>& attachment ) const
{
    std::vector<std::shared_ptr<DataModel::Attachment>> sameShape;
    for ( const auto& placed : placedAttachments_ )
    {
        const auto other = placed.attachment.lock();
        if ( other && other->getLibraryName() == attachment->getLibraryName() &&
             other->getShapeName() == attachment->getShapeName() )
            sameShape.push_back( other );
    }
    return sameShape;
}

void PlaceAttachmentsPlugin::selectPlacedAttachment_( const std::shared_ptr<DataModel::Attachment>& attachment )
{
    if ( !attachment )
        return;

    const auto& range = attachment->getAvailabilityRange();
    const int rangeEnd = std::min( range.stageEnd, DataModel::lastStageOf( sAttachmentJawType( *attachment ) ) );
    const int activeStage = DataModel::getActiveStageIndex();

    Logs::info(
        "Select attachment from list: fdi={} shape='{}' stages[{}-{}] activeStage={}",
        toString( sAttachmentToothId( *attachment ) ), attachment->getShapeName(), range.stageStart, rangeEnd,
        activeStage );

    if ( range.stageStart <= rangeEnd && ( activeStage < range.stageStart || activeStage > rangeEnd ) )
    {
        if ( const auto res = DataModel::StageController::instance().switchTo( { rangeEnd } ); !res )
            Logs::error( "Failed to switch to stage {}; {}", rangeEnd, res.error() );
    }

    updateAttachmentSelection_( attachment );
    // The row is under the cursor already, and scrolling it to the middle would shift it away.
    scrollToSelectedRow_ = false;
    searchLibraryAndShapeFromSelected_();
    updateProposalGfx_();

    // The compass would refuse the attachment anyway: it cannot be moved while the preview is shown
    if ( compassPlugin_ && !showCorrectedAttachments_ )
    {
        if ( !compassPlugin_->isEnabled() )
            PluginsManager::activatePlugin( compassPlugin_ );
        if ( compassPlugin_->isEnabled() )
            compassPlugin_->pickObject( selectedAttachment_ );
    }
}

void PlaceAttachmentsPlugin::prepareCopyOfAttachment_( const std::shared_ptr<DataModel::Attachment>& attachment )
{
    if ( !attachment )
        return;

    std::shared_ptr<DataModel::AttachmentsLibrary> foundLib;
    std::shared_ptr<DataModel::AttachmentShape> foundShape;
    for ( const auto& lib : libraries_ )
    {
        if ( lib->getLibraryName() != attachment->getLibraryName() )
            continue;

        for ( const auto& shape : lib->getShapes() )
        {
            if ( shape->getShapeName() != attachment->getShapeName() )
                continue;

            foundLib = lib;
            foundShape = shape;
            break;
        }
    }

    if ( !foundShape )
    {
        MR::pushNotification(
            { .text =
                  fmt::format( f_tr( "Shape '{}' is not found in the loaded libraries." ), attachment->getShapeName() ),
              .type = MR::NotificationType::Warning } );
        return;
    }

    clearAttachmentSelection_();
    currentAttachmentLib_ = foundLib;
    currentAttachmentShape_ = foundShape;
    defaultScaling_ = computeAttachmentScaling_( *attachment );
    copiedRange_ = attachment->getAvailabilityRange();
    copiedVolumeType_ = attachment->getVolumeModificationType();
    copiedCheckExceptions_ = attachment->getCheckExceptions();
    copiedCheckExceptionsShape_ = foundShape;
    updateProposalGfx_();

    addMode_ = true;
}

MR::Vector3f PlaceAttachmentsPlugin::computeAttachmentScaling_( const DataModel::Attachment& attachment ) const
{
    const MR::AffineXf3f& xf = attachment.getXfFromShape();
    return XfUtils::calculateScalingVectorFromXf( xf );
}

void PlaceAttachmentsPlugin::updateProposalGfx_()
{
    if ( currentAttachmentShape_ )
    {
        attachProposalGfx_->setMesh( currentAttachmentShape_->varMesh() );

        auto modificationType =
            sRestrictModType( currentAttachmentShape_->getVolumeModificationParams().defaultVolumeModificationType );
        attachProposalGfx_->setFrontColor( Coloring::attachmentColor( modificationType ), false );
    }
}

void PlaceAttachmentsPlugin::collectPlacedAttachments_()
{
    placedAttachments_.clear();

    // Iterate through all teeth in both jaws
    const auto teeth = DataModel::getTeeth( DataModel::getActiveJawPair() );
    for ( const auto& tooth : teeth )
    {
        const auto attachments = DataModel::getAttachments( tooth );
        for ( const auto& attachment : attachments )
        {
            if ( !attachment )
                continue;

            PlacedAttachmentData attachmentData;
            attachmentData.tid = tooth.id();
            attachmentData.attachment = attachment;
            placedAttachments_.emplace_back( std::move( attachmentData ) );
        }
    }
}

bool PlaceAttachmentsPlugin::initShapesLibraries_()
{
    libraries_ = Libraries::LibrariesAttachments::loadShapeLibraries( DataModel::getActiveCaseType() );
    return !libraries_.empty();
}

MR_REGISTER_RIBBON_ITEM( PlaceAttachmentsPlugin )
