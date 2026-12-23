#include "WorkflowStepAttachments.h"

#include "../LibrariesAttachmentsManager.h"
#include "../MainThread.h"
#include "WorkflowAvailability.h"

#include "DentalGeometry/AttachmentPlacement.h"
#include "DentalGeometry/AttachmentPositioning.h"

#include "DataModel/Attachment.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/TeethTransforms.h"

#include <magic_enum/magic_enum.hpp>

namespace
{

// preset of configuration, shapes of libraries available for case type, as tool places them
MR::Expected<void> sPlaceByConfiguration( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return MR::unexpected( std::string( "no jaw pair to place attachments on" ) );
    return Workflow::Attachments::placeByPreset(
        jawPair, AttachmentPresets::currentPreset(),
        Libraries::LibrariesAttachments::loadShapeLibraries( jawPair->getCaseType() ),
        MLHelpers::getConfig<SnappingSettings, "technical.Plugins.PlaceAttachmentsPlugin.SnappingSettings">() );
}

} // namespace

namespace Workflow::Attachments
{

Step::Step() : WorkflowStateWithProgress( WorkflowType::Attachments )
{}

void Step::setPlacement( Placement placement )
{
    placement_ = std::move( placement );
}

void Step::setStartWork( StartWork startWork )
{
    startWork_ = std::move( startWork );
}

bool Step::isAvailable() const
{
    return permissionDisabledReason().empty();
}

const std::string& Step::stepName() const
{
    static const std::string name = "Attachments";
    return name;
}

IWorkflowState::Work Step::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Work work;
    if ( !jawPair || !checkWorkflowTypeAvailable( jawPair->getCaseType(), workflowType_, jawPair ) )
        return work;
    // attachment of any kind, put by run or by hand, says pair is someone's work already
    if ( jawPair->isRevisionLocked() || hasAttachments( jawPair ) ||
         !presetAsksForAttachments( jawPair, AttachmentPresets::currentPreset() ) )
        return work;
    work.hasWork = true;
    // tool's at time of call: one closed since gets nothing
    if ( startWork_ )
        work.callback = [this, jawPair]()
        {
            if ( startWork_ )
                startWork_( jawPair );
        };
    return work;
}

void Step::runHeadless(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& /*run*/,
    std::function<void( MR::Expected<void> )> onDone )
{
    // held until scene is changed, so walk and fast forward see step busy till then
    auto progressHolder = startProgressHolding_();
    Threading::MainThread::post(
        [this, jawPair, progressHolder, onDone = std::move( onDone )]()
        {
            auto placed = placement_ ? placement_( jawPair ) : sPlaceByConfiguration( jawPair );
            if ( !placed )
                failProgress_( placed.error() );
            onDone( std::move( placed ) );
        } );
}

bool presetAsksForAttachments(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const AttachmentPresets::Preset& preset )
{
    if ( !jawPair )
        return false;
    for ( const auto& tooth : DataModel::getTeethPresented( jawPair, INT_MAX ) )
    {
        const auto movement = TeethTransforms::getToothDeltaTransform(
            jawPair, tooth.id(), TeethTransforms::ToothTransformDeltaMode::InitialToFinal );
        if ( AttachmentPresets::chooseActivator( preset, tooth.id(), movement ) )
            return true;
    }
    return false;
}

bool hasAttachments( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return false;
    for ( const auto& tooth : DataModel::getTeethPresented( jawPair, INT_MAX ) )
    {
        if ( !DataModel::getAttachments( *tooth ).empty() )
            return true;
    }
    return false;
}

MR::Expected<void> placeByPreset(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const AttachmentPresets::Preset& preset,
    const std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>>& libraries,
    const SnappingSettings& snappingSettings, const AddAttachment& addAttachment )
{
    if ( !jawPair )
        return MR::unexpected( std::string( "no jaw pair to place attachments on" ) );
    for ( const auto& problem : AttachmentPresets::validate( preset ) )
        Logs::warn( "Attachment preset: {}", problem );

    // as tool places by default: tooth carrying anything is someone's decision
    const auto plan = AttachmentPlacement::planByPreset(
        jawPair, preset, libraries, /*skipTeethWithAnyAttachment=*/true, snappingSettings );

    int placed = 0;
    std::string notServed;
    const auto noteNotServed = [&notServed]( const ToothID tooth, const std::string_view why )
    {
        notServed += fmt::format( "{}{} ({})", notServed.empty() ? "" : ", ", tooth.fdi(), why );
    };
    for ( const auto& tooth : plan )
    {
        switch ( tooth.outcome )
        {
        case AttachmentPlacement::Outcome::Place:
            {
                const auto toothObject = DataModel::getTooth( jawPair, tooth.tooth );
                auto attachment = DataModel::makeAttachment( tooth.geometry );
                const bool added = toothObject &&
                    ( addAttachment ? addAttachment( toothObject, std::move( attachment ) )
                                    : DataModel::addAttachment( toothObject, std::move( attachment ) ) );
                if ( added )
                    ++placed;
                else
                    noteNotServed( tooth.tooth, "not taken" );
                break;
            }
        case AttachmentPlacement::Outcome::UnknownActivator:
        case AttachmentPlacement::Outcome::StaleActivator:
        case AttachmentPlacement::Outcome::NoShape:
        case AttachmentPlacement::Outcome::NoPlaceOnCrown:
            noteNotServed( tooth.tooth, magic_enum::enum_name( tooth.outcome ) );
            break;
        default:
            break;
        }
    }

    Logs::info( "Attachments step: {} attachments placed automatically", placed );
    if ( notServed.empty() )
        return {};
    if ( placed == 0 )
        return MR::unexpected( "no attachment could be placed; teeth: " + notServed );
    Logs::warn( "Attachments step: could not place on teeth: {}", notServed );
    return {};
}

} // namespace Workflow::Attachments
