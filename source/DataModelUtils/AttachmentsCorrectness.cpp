#include "AttachmentsCorrectness.h"

#include "i18n.h"

#include "DataModel/Gingiva.h"
#include "DataModel/ToothStagesUtils.h"

#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshMeshDistance.h"

namespace
{

constexpr size_t cMaxProblemLinesShown = 12;

using Settings = AttachmentsCorrectness::CheckSettings;

// The session settings, and the config they were last reconciled with
struct SessionCheckSettings
{
    Settings session = AttachmentsCorrectness::checkSettingsFromConfig();
    Settings configSeen = session;
};

SessionCheckSettings& sSessionCheckSettings()
{
    static SessionCheckSettings sessionCheckSettings;
    return sessionCheckSettings;
}

template <typename T>
void sAdoptConfigChange( T& sessionValue, const T& configSeenValue, const T& configValue )
{
    if ( configSeenValue != configValue )
        sessionValue = configValue;
}

void sAdoptConfigChanges( SessionCheckSettings& state, const Settings& config )
{
    if ( state.configSeen == config )
        return;
    Settings& session = state.session;
    const Settings& seen = state.configSeen;
    for ( size_t checkIndex = 0; checkIndex < session.checksOn.size(); ++checkIndex )
        sAdoptConfigChange( session.checksOn[checkIndex], seen.checksOn[checkIndex], config.checksOn[checkIndex] );
    sAdoptConfigChange( session.closeToGumDistance, seen.closeToGumDistance, config.closeToGumDistance );
    sAdoptConfigChange( session.closeToNeighborDistance, seen.closeToNeighborDistance, config.closeToNeighborDistance );
    sAdoptConfigChange( session.checkAllStages, seen.checkAllStages, config.checkAllStages );
    sAdoptConfigChange( session.checkAllProblems, seen.checkAllProblems, config.checkAllProblems );
    state.configSeen = config;
}

bool sConfigTurnsOn( const DataModel::AttachmentCheck check )
{
    switch ( check )
    {
    case DataModel::AttachmentCheck::ToothContact:
        return MLHelpers::getConfig<bool, "technical.Attachments.checkToothContact">();
    case DataModel::AttachmentCheck::StageRange:
        return MLHelpers::getConfig<bool, "technical.Attachments.checkStageRange">();
    case DataModel::AttachmentCheck::OppositeJawTeeth:
        return MLHelpers::getConfig<bool, "technical.Attachments.checkOppositeJawCollision">();
    case DataModel::AttachmentCheck::OtherAttachments:
        return MLHelpers::getConfig<bool, "technical.Attachments.checkAttachmentCollision">();
    case DataModel::AttachmentCheck::GingivaCollision:
        return MLHelpers::getConfig<bool, "technical.Attachments.checkGingivaCollision">();
    case DataModel::AttachmentCheck::CloseToGum:
        return MLHelpers::getConfig<bool, "technical.Attachments.checkCloseToGum">();
    case DataModel::AttachmentCheck::CloseToNeighbor:
        return MLHelpers::getConfig<bool, "technical.Attachments.checkCloseToNeighbor">();
    }
    MLHelpers::fatalError( "Attachments correctness: a check without its config key" );
}

} // namespace

namespace AttachmentsCorrectness
{

CheckSettings checkSettingsFromConfig()
{
    CheckSettings settings;
    for ( const DataModel::AttachmentCheck check : DataModel::cAttachmentChecks )
        settings.setOn( check, sConfigTurnsOn( check ) );
    settings.closeToGumDistance = MLHelpers::getConfig<float, "technical.Attachments.checkCloseToGumDistance">();
    settings.closeToNeighborDistance =
        MLHelpers::getConfig<float, "technical.Attachments.checkCloseToNeighborDistance">();
    settings.checkAllStages = MLHelpers::getConfig<bool, "technical.Attachments.checkAllStages">();
    settings.checkAllProblems = MLHelpers::getConfig<bool, "technical.Attachments.checkAllProblems">();
    return settings;
}

CheckSettings sessionCheckSettings()
{
    auto& state = sSessionCheckSettings();
    sAdoptConfigChanges( state, checkSettingsFromConfig() );
    return state.session;
}

void setSessionCheckSettings( const CheckSettings& settings )
{
    auto& state = sSessionCheckSettings();
    sAdoptConfigChanges( state, checkSettingsFromConfig() );
    if ( state.session == settings )
        return;
    state.session = settings;
    DataModel::signal()( Event::Type::AttachmentChecksChanged );
}

} // namespace AttachmentsCorrectness

namespace
{

struct PositionedMesh
{
    const MR::Mesh* mesh = nullptr;
    const MR::FaceBitSet* region = nullptr; // the whole mesh when null
    MR::AffineXf3f worldXf;
    MR::Box3f worldBox;
};

PositionedMesh sMakePositionedMesh( const MR::Mesh* mesh, const MR::AffineXf3f& worldXf )
{
    PositionedMesh result;
    if ( !mesh )
        return result;

    result.mesh = mesh;
    result.worldXf = worldXf;
    result.worldBox = MR::transformed( mesh->getBoundingBox(), worldXf );
    return result;
}

bool sMeshesIntersect( const PositionedMesh& a, const PositionedMesh& b )
{
    if ( !a.mesh || !b.mesh )
        return false;

    if ( !a.worldBox.intersects( b.worldBox ) )
        return false;

    const MR::AffineXf3f rigidB2A = a.worldXf.inverse() * b.worldXf;
    return !MR::findCollidingTriangles(
                MR::MeshPart( *a.mesh, a.region ), MR::MeshPart( *b.mesh, b.region ), &rigidB2A, true )
                .empty();
}

bool sMeshesCloserThan( const PositionedMesh& a, const PositionedMesh& b, const float threshold )
{
    if ( !a.mesh || !b.mesh )
        return false;

    if ( !a.worldBox.intersects( b.worldBox.expanded( MR::Vector3f::diagonal( threshold ) ) ) )
        return false;

    const MR::AffineXf3f rigidB2A = a.worldXf.inverse() * b.worldXf;
    const float threshSq = threshold * threshold;
    return MR::findDistance( MR::MeshPart( *a.mesh, a.region ), MR::MeshPart( *b.mesh, b.region ), &rigidB2A, threshSq )
               .distSq < threshSq;
}

struct AttachmentEntry
{
    std::shared_ptr<DataModel::Attachment> attachment;
    const MR::Mesh* toothMesh = nullptr;
    ToothID tid;
    int firstStage = 0;
    int lastStage = 0;
    bool rangeProducible = false;
    std::shared_ptr<MR::Mesh> bakedMesh;

    bool takesPartIn( const DataModel::AttachmentCheck check ) const
    {
        return attachment->getCheckExceptions().takesPartIn( check );
    }
};

std::vector<AttachmentEntry> sCollectAttachments(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const bool bakeMeshes = true )
{
    std::vector<AttachmentEntry> entries;
    for ( const auto& tooth : DataModel::getTeeth( jawPair ) )
    {
        const MR::Mesh* toothMesh = tooth.value() ? tooth.value()->meshPtr() : nullptr;
        for ( const auto& attachment : DataModel::getAttachments( tooth ) )
        {
            if ( !attachment )
                continue;

            AttachmentEntry entry;
            entry.attachment = attachment;
            entry.toothMesh = toothMesh;
            entry.tid = tooth.id();

            const auto& range = attachment->getAvailabilityRange();
            entry.firstStage = range.stageStart;
            entry.lastStage = std::min( range.stageEnd, DataModel::lastStageOf( entry.tid.jawType() ) );
            entry.rangeProducible = entry.firstStage >= 0 && entry.firstStage <= entry.lastStage;

            if ( bakeMeshes )
            {
                if ( const auto* meshPtr = attachment->meshPtr() )
                {
                    auto baked = std::make_shared<MR::Mesh>( *meshPtr );
                    baked->transform( attachment->xf() );
                    entry.bakedMesh = std::move( baked );
                }
            }

            entries.push_back( std::move( entry ) );
        }
    }
    return entries;
}

std::string sAttachmentTitle( const AttachmentEntry& entry )
{
    return fmt::format( f_tr( "tooth {}, '{}'" ), toString( entry.tid ), entry.attachment->getShapeName() );
}

void sPushProblem(
    std::vector<AttachmentsCorrectness::Problem>& problems, AttachmentsCorrectness::ProblemType type,
    const AttachmentEntry& entry, int stageIndex, std::string text,
    std::weak_ptr<DataModel::Attachment> otherAttachment = {}, ToothID otherTid = {} )
{
    AttachmentsCorrectness::Problem problem;
    problem.type = type;
    problem.tid = entry.tid;
    problem.attachment = entry.attachment;
    problem.otherAttachment = std::move( otherAttachment );
    problem.otherTid = otherTid;
    problem.stageIndex = stageIndex;
    problem.text = std::move( text );
    problems.push_back( std::move( problem ) );
}

bool sHasProblem(
    const std::vector<AttachmentsCorrectness::Problem>& problems, const DataModel::Attachment* attachment )
{
    return std::any_of(
        problems.begin(), problems.end(),
        [attachment]( const AttachmentsCorrectness::Problem& problem )
        {
            return problem.attachment.lock().get() == attachment || problem.otherAttachment.lock().get() == attachment;
        } );
}

void sCheckDegenerateRanges(
    const std::vector<AttachmentEntry>& entries, const DataModel::Attachment* onlyForAttachment,
    const bool firstProblemOnly, std::vector<AttachmentsCorrectness::Problem>& problems )
{
    for ( const auto& entry : entries )
    {
        if ( onlyForAttachment && entry.attachment.get() != onlyForAttachment )
            continue;
        if ( firstProblemOnly && sHasProblem( problems, entry.attachment.get() ) )
            continue;
        if ( !entry.takesPartIn( DataModel::AttachmentCheck::StageRange ) )
            continue;

        const auto& range = entry.attachment->getAvailabilityRange();
        const int lastStage = DataModel::lastStageOf( entry.tid.jawType() );

        const auto verdict = AttachmentsCorrectness::classifyRange( range, lastStage );
        // a jaw without a final position produces no aligners, only a corrupt range is still the attachment own fault
        if ( !AttachmentsCorrectness::hasStagesToCheck( lastStage ) &&
             verdict != AttachmentsCorrectness::RangeVerdict::Empty )
            continue;

        std::string text;
        switch ( verdict )
        {
        case AttachmentsCorrectness::RangeVerdict::Ok:
            continue;
        case AttachmentsCorrectness::RangeVerdict::Empty:
            text = fmt::format(
                f_tr( "{}: availability range is empty ({}-{})." ), sAttachmentTitle( entry ), range.stageStart,
                range.stageEnd );
            break;
        case AttachmentsCorrectness::RangeVerdict::StartsAfterLastStage:
            text = fmt::format(
                f_tr(
                    "{}: starts on stage {} while the last stage of the jaw is {} - the attachment is never "
                    "produced." ),
                sAttachmentTitle( entry ), range.stageStart, lastStage );
            break;
        case AttachmentsCorrectness::RangeVerdict::InitialModelOnly:
            text = fmt::format(
                f_tr( "{}: present on the initial model only and disappears from aligner 1." ),
                sAttachmentTitle( entry ) );
            break;
        }

        sPushProblem( problems, AttachmentsCorrectness::ProblemType::DegenerateRange, entry, -1, std::move( text ) );
    }
}

void sCheckToothContact(
    const std::vector<AttachmentEntry>& entries, const DataModel::Attachment* onlyForAttachment,
    std::vector<AttachmentsCorrectness::Problem>& problems )
{
    for ( const auto& entry : entries )
    {
        if ( onlyForAttachment && entry.attachment.get() != onlyForAttachment )
            continue;
        if ( !entry.takesPartIn( DataModel::AttachmentCheck::ToothContact ) )
            continue;

        // Shapes modifying no volume are dropped when the printable model is built, contact means nothing for them.
        if ( entry.attachment->getVolumeModificationType() ==
             DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION )
            continue;

        const auto& attachmentMesh = entry.attachment->meshPtr();
        // An empty attachment mesh would pass the insideness test as trivially inside.
        if ( !entry.toothMesh || !attachmentMesh || attachmentMesh->topology.numValidFaces() == 0 )
            continue;

        const auto contactVerdict = AttachmentsCorrectness::classifyToothContact(
            *attachmentMesh, *entry.toothMesh, entry.attachment->getXfFromShape() );
        if ( contactVerdict == AttachmentsCorrectness::ToothContactVerdict::Ok )
            continue;

        AttachmentsCorrectness::ProblemType type = AttachmentsCorrectness::ProblemType::NoToothContact;
        std::string text;
        if ( contactVerdict == AttachmentsCorrectness::ToothContactVerdict::NoContact )
            text = fmt::format(
                f_tr( "{}: does not touch the tooth - the attachment has no effect." ), sAttachmentTitle( entry ) );
        else
        {
            type = AttachmentsCorrectness::ProblemType::SunkIntoTooth;
            text = fmt::format(
                f_tr( "{}: is fully sunk into the tooth - the attachment has no effect." ), sAttachmentTitle( entry ) );
        }

        sPushProblem( problems, type, entry, -1, std::move( text ) );
    }
}

using PositionedAttachments = std::vector<std::pair<const AttachmentEntry*, PositionedMesh>>;

PositionedAttachments sPositionAttachments(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<AttachmentEntry>& entries, const int stage,
    const bool fromScene )
{
    PositionedAttachments positioned;
    for ( const auto& entry : entries )
    {
        if ( !entry.rangeProducible || stage < entry.firstStage || stage > entry.lastStage )
            continue;

        if ( !DataModel::isToothPresented( jawPair, entry.tid, stage ) )
            continue;

        if ( fromScene )
            positioned.emplace_back(
                &entry, sMakePositionedMesh( entry.attachment->meshPtr(), entry.attachment->worldXf() ) );
        else
        {
            const MR::AffineXf3f toothWorldXf =
                DataModel::calcToothStageWorldTransform( jawPair, entry.tid, stage, true );
            positioned.emplace_back( &entry, sMakePositionedMesh( entry.bakedMesh.get(), toothWorldXf ) );
        }
    }
    return positioned;
}

struct StageContext
{
    const std::shared_ptr<DataModel::JawPair>& jawPair;
    int stage = 0;
    const PositionedAttachments& available;
    const DataModel::Attachment* onlyForAttachment = nullptr;
    std::set<std::pair<const void*, const void*>>& reportedPairs;
    std::vector<AttachmentsCorrectness::Problem>& problems;
    bool useScenePositions = false;
    // the stage loop stops looking at a problem on the first stage it shows up on
    bool scansAllStages = false;
    bool firstProblemOnly = false;

    bool wasReported( const void* a, const void* b ) const { return reportedPairs.count( { a, b } ) > 0; }
    bool alreadyReported( const void* a, const void* b ) { return !reportedPairs.emplace( a, b ).second; }
    bool skipPair( const DataModel::Attachment* a, const DataModel::Attachment* b = nullptr ) const
    {
        return onlyForAttachment && onlyForAttachment != a && onlyForAttachment != b;
    }
    // has the problem it is reported with, when only the first one is looked for
    bool isSettled( const DataModel::Attachment* attachment ) const
    {
        return firstProblemOnly && sHasProblem( problems, attachment );
    }
    MR::AffineXf3f toothXf( const std::shared_ptr<DataModel::Tooth>& tooth ) const
    {
        return useScenePositions ? tooth->worldXf()
                                 : DataModel::calcToothStageWorldTransform( jawPair, tooth->getToothID(), stage, true );
    }
    std::string stageText() const
    {
        return scansAllStages ? fmt::format( f_tr( "at least on stage {}" ), stage )
                              : fmt::format( f_tr( "on stage {}" ), stage );
    }
};

void sCheckAttachmentCollisions( StageContext& context )
{
    for ( size_t i = 0; i + 1 < context.available.size(); ++i )
    {
        const auto& [entryA, meshA] = context.available[i];
        for ( size_t j = i + 1; j < context.available.size(); ++j )
        {
            const auto& [entryB, meshB] = context.available[j];
            if ( context.skipPair( entryA->attachment.get(), entryB->attachment.get() ) )
                continue;
            if ( !entryA->takesPartIn( DataModel::AttachmentCheck::OtherAttachments ) ||
                 !entryB->takesPartIn( DataModel::AttachmentCheck::OtherAttachments ) )
                continue;
            if ( context.wasReported( entryA->attachment.get(), entryB->attachment.get() ) )
                continue;
            if ( context.isSettled( entryA->attachment.get() ) && context.isSettled( entryB->attachment.get() ) )
                continue;
            if ( !sMeshesIntersect( meshA, meshB ) )
                continue;

            context.alreadyReported( entryA->attachment.get(), entryB->attachment.get() );
            sPushProblem(
                context.problems, AttachmentsCorrectness::ProblemType::AttachmentCollision, *entryA, context.stage,
                fmt::format(
                    f_tr( "{} intersects {} {}." ), sAttachmentTitle( *entryA ), sAttachmentTitle( *entryB ),
                    context.stageText() ),
                entryB->attachment );
        }
    }
}

void sCheckOppositeJawTeeth( StageContext& context )
{
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        const JawType attachmentsJaw = getOppositeJaw( jawType );
        const bool hasAttachmentsToTest = std::any_of(
            context.available.begin(), context.available.end(),
            [&context, attachmentsJaw]( const auto& item )
            {
                return item.first->tid.jawType() == attachmentsJaw &&
                    !context.skipPair( item.first->attachment.get() ) &&
                    item.first->takesPartIn( DataModel::AttachmentCheck::OppositeJawTeeth );
            } );
        if ( !hasAttachmentsToTest )
            continue;

        std::vector<std::pair<ToothID, PositionedMesh>> teethOfThisJaw;
        for ( const auto& tooth : DataModel::getTeethPresented( context.jawPair, context.stage, jawType ) )
            teethOfThisJaw.emplace_back(
                tooth.id(), sMakePositionedMesh( tooth.value()->meshPtr(), context.toothXf( tooth.value() ) ) );

        for ( const auto& [entry, attachMesh] : context.available )
        {
            if ( entry->tid.jawType() != attachmentsJaw || context.skipPair( entry->attachment.get() ) )
                continue;
            if ( !entry->takesPartIn( DataModel::AttachmentCheck::OppositeJawTeeth ) )
                continue;

            for ( const auto& [toothId, toothMesh] : teethOfThisJaw )
            {
                if ( context.isSettled( entry->attachment.get() ) )
                    break;
                if ( !sMeshesIntersect( attachMesh, toothMesh ) )
                    continue;
                if ( context.alreadyReported( entry->attachment.get(), toothMesh.mesh ) )
                    continue;

                sPushProblem(
                    context.problems, AttachmentsCorrectness::ProblemType::OppositeJawCollision, *entry, context.stage,
                    fmt::format(
                        f_tr( "{} intersects tooth {} of the opposite jaw {}." ), sAttachmentTitle( *entry ),
                        toString( toothId ), context.stageText() ),
                    {}, toothId );
            }
        }
    }
}

bool sChecksGingivaCollision( const Settings& settings, const AttachmentEntry& entry )
{
    return settings.isOn( DataModel::AttachmentCheck::GingivaCollision ) &&
        entry.takesPartIn( DataModel::AttachmentCheck::GingivaCollision );
}

bool sChecksCloseToGum( const Settings& settings, const AttachmentEntry& entry )
{
    return settings.isOn( DataModel::AttachmentCheck::CloseToGum ) &&
        entry.takesPartIn( DataModel::AttachmentCheck::CloseToGum );
}

void sCheckGingiva( StageContext& context, const Settings& settings )
{
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto gingiva = DataModel::getGingiva( context.jawPair, jawType );
        if ( !gingiva )
            continue;

        bool needsMesh = false;
        for ( const auto& [entry, attachMesh] : context.available )
        {
            if ( entry->tid.jawType() != jawType || context.skipPair( entry->attachment.get() ) )
                continue;
            if ( context.wasReported( entry->attachment.get(), gingiva.get() ) ||
                 context.isSettled( entry->attachment.get() ) )
                continue;
            if ( sChecksGingivaCollision( settings, *entry ) ||
                 ( sChecksCloseToGum( settings, *entry ) &&
                   !context.wasReported( gingiva.get(), entry->attachment.get() ) ) )
            {
                needsMesh = true;
                break;
            }
        }
        if ( !needsMesh )
            continue;

        std::optional<decltype( gingiva->generatePerStageMesh( context.stage, false ) )> stageGeometry;
        const MR::Mesh* rawGingivaMesh = nullptr;
        const MR::FaceBitSet* crownFaces = nullptr;
        MR::AffineXf3f gingivaWorldXf;
        if ( context.useScenePositions )
        {
            rawGingivaMesh = gingiva->meshPtr();
            crownFaces = &gingiva->getRegions().crown;
            gingivaWorldXf = gingiva->worldXf();
        }
        else
        {
            stageGeometry.emplace( gingiva->generatePerStageMesh( context.stage, false ) );
            if ( !*stageGeometry )
                continue;
            rawGingivaMesh = &( *stageGeometry )->mesh;
            crownFaces = &( *stageGeometry )->regions.crown;
            gingivaWorldXf =
                DataModel::getJawWorldTransform( context.jawPair, jawType, context.stage, true ) * gingiva->xf();
        }
        if ( !rawGingivaMesh )
            continue;

        PositionedMesh gingivaMesh = sMakePositionedMesh( rawGingivaMesh, gingivaWorldXf );
        if ( !gingivaMesh.mesh )
            continue;
        // the faces under the crowns are covered by the teeth: the doctor never sees them
        const MR::FaceBitSet visibleFaces = rawGingivaMesh->topology.getValidFaces() - *crownFaces;
        if ( crownFaces->any() )
            gingivaMesh.region = &visibleFaces;

        for ( const auto& [entry, attachMesh] : context.available )
        {
            if ( entry->tid.jawType() != jawType || context.skipPair( entry->attachment.get() ) )
                continue;
            if ( context.wasReported( entry->attachment.get(), gingiva.get() ) ||
                 context.isSettled( entry->attachment.get() ) )
                continue;

            if ( sChecksGingivaCollision( settings, *entry ) && sMeshesIntersect( attachMesh, gingivaMesh ) )
            {
                context.alreadyReported( entry->attachment.get(), gingiva.get() );
                sPushProblem(
                    context.problems, AttachmentsCorrectness::ProblemType::GingivaCollision, *entry, context.stage,
                    fmt::format(
                        f_tr( "{} intersects the gingiva {}." ), sAttachmentTitle( *entry ), context.stageText() ) );
            }
            else if (
                sChecksCloseToGum( settings, *entry ) &&
                !context.wasReported( gingiva.get(), entry->attachment.get() ) &&
                sMeshesCloserThan( attachMesh, gingivaMesh, settings.closeToGumDistance ) )
            {
                context.alreadyReported( gingiva.get(), entry->attachment.get() );
                sPushProblem(
                    context.problems, AttachmentsCorrectness::ProblemType::CloseToGum, *entry, context.stage,
                    fmt::format(
                        f_tr( "{} is closer than {} mm to the gingiva {}." ), sAttachmentTitle( *entry ),
                        settings.closeToGumDistance, context.stageText() ) );
            }
        }
    }
}

struct NeighborTooth
{
    ToothID tid;
    PositionedMesh mesh;
};

// An attachment of the neighbor close to `entry` is reported for both of them, in a text that names them both
void sCheckCloseToNeighborAttachments(
    StageContext& context, const AttachmentEntry& entry, const PositionedMesh& attachMesh,
    const NeighborTooth& neighbor, const float threshold )
{
    for ( const auto& [otherEntry, otherMesh] : context.available )
    {
        if ( otherEntry->tid != neighbor.tid || !otherMesh.mesh ||
             !otherEntry->takesPartIn( DataModel::AttachmentCheck::CloseToNeighbor ) )
            continue;
        if ( context.wasReported( entry.attachment.get(), otherEntry->attachment.get() ) ||
             context.wasReported( otherEntry->attachment.get(), entry.attachment.get() ) ||
             context.wasReported( otherEntry->attachment.get(), attachMesh.mesh ) )
            continue;
        if ( !sMeshesCloserThan( attachMesh, otherMesh, threshold ) )
            continue;

        context.alreadyReported( entry.attachment.get(), neighbor.mesh.mesh );
        // keyed by the other's mesh, not the attachment, so a collision of the two on a later stage is still reported
        context.alreadyReported( entry.attachment.get(), otherMesh.mesh );
        sPushProblem(
            context.problems, AttachmentsCorrectness::ProblemType::CloseToNeighborAttachment, entry, context.stage,
            fmt::format(
                f_tr( "Attachments {} and {} are closer than {} mm to each other {}." ), sAttachmentTitle( entry ),
                sAttachmentTitle( *otherEntry ), threshold, context.stageText() ),
            otherEntry->attachment, neighbor.tid );
        return;
    }
}

void sCheckCloseToOneNeighbor(
    StageContext& context, const AttachmentEntry& entry, const PositionedMesh& attachMesh,
    const NeighborTooth& neighbor, const float threshold )
{
    if ( context.wasReported( entry.attachment.get(), neighbor.mesh.mesh ) )
        return;

    if ( sMeshesCloserThan( attachMesh, neighbor.mesh, threshold ) )
    {
        context.alreadyReported( entry.attachment.get(), neighbor.mesh.mesh );
        sPushProblem(
            context.problems, AttachmentsCorrectness::ProblemType::CloseToNeighborTooth, entry, context.stage,
            fmt::format(
                f_tr( "{} is closer than {} mm to the neighboring tooth {} {}." ), sAttachmentTitle( entry ), threshold,
                toString( neighbor.tid ), context.stageText() ),
            {}, neighbor.tid );
    }
    else
        sCheckCloseToNeighborAttachments( context, entry, attachMesh, neighbor, threshold );
}

void sCheckCloseToNeighbor( StageContext& context, const float threshold )
{
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        std::vector<NeighborTooth> teethOfJaw;
        for ( const auto& tooth : DataModel::getTeethPresented( context.jawPair, context.stage, jawType ) )
            teethOfJaw.push_back(
                { tooth.id(), sMakePositionedMesh( tooth.value()->meshPtr(), context.toothXf( tooth.value() ) ) } );

        for ( const auto& [entry, attachMesh] : context.available )
        {
            if ( entry->tid.jawType() != jawType || context.skipPair( entry->attachment.get() ) || !attachMesh.mesh )
                continue;
            if ( !entry->takesPartIn( DataModel::AttachmentCheck::CloseToNeighbor ) )
                continue;

            const DentalBitset neighborIds = DataModel::getNeighborTeethIds(
                context.jawPair, entry->tid, context.stage, DataModel::OppositeNeighborsToInclude::None );
            for ( const auto& neighbor : teethOfJaw )
                if ( neighborIds[neighbor.tid] && neighbor.mesh.mesh && !context.isSettled( entry->attachment.get() ) )
                    sCheckCloseToOneNeighbor( context, *entry, attachMesh, neighbor, threshold );
        }
    }
}

bool sChecksGingiva( const Settings& settings )
{
    return settings.isOn( DataModel::AttachmentCheck::GingivaCollision ) ||
        settings.isOn( DataModel::AttachmentCheck::CloseToGum );
}

void sCheckOneStage( StageContext& context, const Settings& settings )
{
    bool gingivaChecked = false; // one pass over the gingiva runs both of its checks
    for ( const DataModel::AttachmentCheck check : DataModel::cAttachmentChecks )
    {
        if ( !settings.isOn( check ) )
            continue;
        switch ( check )
        {
        case DataModel::AttachmentCheck::ToothContact:
        case DataModel::AttachmentCheck::StageRange:
            break;
        case DataModel::AttachmentCheck::OppositeJawTeeth:
            sCheckOppositeJawTeeth( context );
            break;
        case DataModel::AttachmentCheck::OtherAttachments:
            sCheckAttachmentCollisions( context );
            break;
        case DataModel::AttachmentCheck::GingivaCollision:
        case DataModel::AttachmentCheck::CloseToGum:
            if ( !gingivaChecked )
                sCheckGingiva( context, settings );
            gingivaChecked = true;
            break;
        case DataModel::AttachmentCheck::CloseToNeighbor:
            sCheckCloseToNeighbor( context, settings.closeToNeighborDistance );
            break;
        }
    }
}

// Whether any check that looks at positions on a stage is on
bool sRunsPerStage( const Settings& settings )
{
    return settings.isOn( DataModel::AttachmentCheck::OppositeJawTeeth ) ||
        settings.isOn( DataModel::AttachmentCheck::OtherAttachments ) || sChecksGingiva( settings ) ||
        settings.isOn( DataModel::AttachmentCheck::CloseToNeighbor );
}

enum class StageScope
{
    AllStages, // every stage of the plan, or the current one only, as CheckSettings::checkAllStages says
    CurrentStage, // the current stage always: the gingiva is not rebuilt for every stage, it takes too long
};

StageScope sStageScopeOf( const DataModel::AttachmentCheck check )
{
    switch ( check )
    {
    case DataModel::AttachmentCheck::GingivaCollision:
    case DataModel::AttachmentCheck::CloseToGum:
        return StageScope::CurrentStage;
    case DataModel::AttachmentCheck::ToothContact:
    case DataModel::AttachmentCheck::StageRange:
    case DataModel::AttachmentCheck::OppositeJawTeeth:
    case DataModel::AttachmentCheck::OtherAttachments:
    case DataModel::AttachmentCheck::CloseToNeighbor:
        return StageScope::AllStages;
    }
    MLHelpers::fatalError( "Attachments correctness: a check without its stage scope" );
}

// The settings with the checks of `scope` alone left on
Settings sChecksOfScope( const Settings& settings, const StageScope scope )
{
    Settings scopeSettings = settings;
    for ( const DataModel::AttachmentCheck check : DataModel::cAttachmentChecks )
        if ( sStageScopeOf( check ) != scope )
            scopeSettings.setOn( check, false );
    return scopeSettings;
}

// Returns how many stages were examined; empty when the stage-dependent checks did not run at all.
std::optional<int> sCollectStageProblems(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<AttachmentEntry>& entries,
    const Settings& settings, const DataModel::Attachment* onlyForAttachment, const int currentStage,
    std::vector<AttachmentsCorrectness::Problem>& problems )
{
    if ( !AttachmentsCorrectness::hasStagesToCheck( DataModel::lastStageOf( JawType::Unknown ) ) )
    {
        Logs::info( "Attachments correctness: stage checks skipped, no jaw has a final position" );
        return {};
    }

    if ( settings.isOn( DataModel::AttachmentCheck::StageRange ) )
        sCheckDegenerateRanges( entries, onlyForAttachment, !settings.checkAllProblems, problems );

    const Settings stageSettings = sChecksOfScope( settings, StageScope::AllStages );
    const Settings currentStageSettings = sChecksOfScope( settings, StageScope::CurrentStage );
    if ( !sRunsPerStage( stageSettings ) && !sRunsPerStage( currentStageSettings ) )
        return {};

    int lastStage = 0;
    for ( const auto& entry : entries )
        lastStage = std::max( lastStage, entry.lastStage );

    std::set<std::pair<const void*, const void*>> reportedPairs;
    const int firstScannedStage = settings.checkAllStages ? 0 : currentStage;
    const int lastScannedStage = settings.checkAllStages ? lastStage : std::min( currentStage, lastStage );
    for ( int stage = firstScannedStage; stage <= lastScannedStage; ++stage )
    {
        const PositionedAttachments availableHere = sPositionAttachments( jawPair, entries, stage, false );
        if ( availableHere.empty() )
            continue;

        if ( onlyForAttachment &&
             std::none_of(
                 availableHere.begin(), availableHere.end(), [onlyForAttachment]( const auto& item )
                 { return item.first->attachment.get() == onlyForAttachment; } ) )
            continue;

        StageContext context{
            .jawPair = jawPair,
            .stage = stage,
            .available = availableHere,
            .onlyForAttachment = onlyForAttachment,
            .reportedPairs = reportedPairs,
            .problems = problems,
            .scansAllStages = settings.checkAllStages,
            .firstProblemOnly = !settings.checkAllProblems };
        sCheckOneStage( context, stageSettings );
    }

    if ( sRunsPerStage( currentStageSettings ) )
    {
        const PositionedAttachments gingivaAvailable = sPositionAttachments( jawPair, entries, currentStage, false );
        if ( !gingivaAvailable.empty() &&
             ( !onlyForAttachment ||
               std::any_of(
                   gingivaAvailable.begin(), gingivaAvailable.end(), [onlyForAttachment]( const auto& item )
                   { return item.first->attachment.get() == onlyForAttachment; } ) ) )
        {
            StageContext context{
                .jawPair = jawPair,
                .stage = currentStage,
                .available = gingivaAvailable,
                .onlyForAttachment = onlyForAttachment,
                .reportedPairs = reportedPairs,
                .problems = problems,
                .firstProblemOnly = !settings.checkAllProblems };
            sCheckOneStage( context, currentStageSettings );
        }
    }

    return std::max( 0, lastScannedStage - firstScannedStage + 1 );
}

std::vector<AttachmentsCorrectness::Problem> sCollectProblems(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const Settings& settings,
    const DataModel::Attachment* onlyForAttachment, const AttachmentsCorrectness::CheckLog log )
{
    std::vector<AttachmentsCorrectness::Problem> problems;
    if ( !jawPair )
        return problems;

    const auto startTime = std::chrono::steady_clock::now();

    const std::vector<AttachmentEntry> entries = sCollectAttachments( jawPair );
    if ( entries.empty() )
        return problems;

    if ( settings.isOn( DataModel::AttachmentCheck::ToothContact ) )
        sCheckToothContact( entries, onlyForAttachment, problems );

    const int currentStage = DataModel::getActiveStageIndex();
    const std::optional<int> scannedStageCount =
        sCollectStageProblems( jawPair, entries, settings, onlyForAttachment, currentStage, problems );

    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - startTime );
    const std::string summary = fmt::format(
        "Attachments correctness: {} attachment(s) over {} stage(s), gingiva stage {}, in {} ms{}, problems: {}",
        entries.size(), scannedStageCount.value_or( 0 ), currentStage, elapsed.count(),
        onlyForAttachment ? ", single attachment" : "", problems.size() );
    if ( log == AttachmentsCorrectness::CheckLog::TraceSummary )
        Logs::trace( "{}", summary );
    else
    {
        Logs::info( "{}", summary );
        for ( const auto& problem : problems )
            Logs::warn( "Attachments correctness: {}", problem.text );
    }

    return problems;
}

} // namespace

namespace AttachmentsCorrectness
{

bool hasStagesToCheck( const int lastStage )
{
    return lastStage >= 1;
}

RangeVerdict classifyRange( const DataModel::Attachment::AvailabilityRange& range, const int lastStage )
{
    if ( range.stageStart < 0 || range.stageEnd < range.stageStart )
        return RangeVerdict::Empty;

    if ( range.stageStart > lastStage )
        return RangeVerdict::StartsAfterLastStage;

    if ( range.stageStart == 0 && std::min( range.stageEnd, lastStage ) == 0 )
        return RangeVerdict::InitialModelOnly;

    return RangeVerdict::Ok;
}

ToothContactVerdict classifyToothContact(
    const MR::Mesh& attachmentMesh, const MR::Mesh& toothMesh, const MR::AffineXf3f& attachmentToTooth )
{
    const MR::AffineXf3f toothToAttachment = attachmentToTooth.inverse();
    if ( !MR::findCollidingTriangles( attachmentMesh, toothMesh, &toothToAttachment, true ).empty() )
        return ToothContactVerdict::Ok;

    return MR::isNonIntersectingInside( attachmentMesh, toothMesh, &toothToAttachment )
        ? ToothContactVerdict::SunkIntoTooth
        : ToothContactVerdict::NoContact;
}

std::vector<Problem> check(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const CheckSettings& settings, const CheckLog log )
{
    return sCollectProblems( jawPair, settings, nullptr, log );
}

std::vector<Problem> checkAttachment(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<DataModel::Attachment>& attachment,
    const CheckSettings& settings )
{
    if ( !attachment )
        return {};

    return sCollectProblems( jawPair, settings, attachment.get(), CheckLog::Problems );
}

std::vector<Problem> checkShown(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int stage, const CheckSettings& settings )
{
    std::vector<Problem> problems;
    if ( !jawPair )
        return problems;

    if ( !hasStagesToCheck( DataModel::lastStageOf( JawType::Unknown ) ) )
        return problems;

    const std::vector<AttachmentEntry> entries = sCollectAttachments( jawPair, false );
    if ( entries.empty() )
        return problems;

    const PositionedAttachments available = sPositionAttachments( jawPair, entries, stage, true );
    if ( available.empty() )
        return problems;

    std::set<std::pair<const void*, const void*>> reportedPairs;
    StageContext context{
        .jawPair = jawPair,
        .stage = stage,
        .available = available,
        .reportedPairs = reportedPairs,
        .problems = problems,
        .useScenePositions = true,
        .firstProblemOnly = !settings.checkAllProblems };
    sCheckOneStage( context, settings );

    return problems;
}

std::vector<Problem> checkStageIndependent(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const CheckSettings& settings )
{
    std::vector<Problem> problems;
    if ( !jawPair )
        return problems;

    const std::vector<AttachmentEntry> entries = sCollectAttachments( jawPair, false );
    if ( entries.empty() )
        return problems;

    if ( settings.isOn( DataModel::AttachmentCheck::ToothContact ) )
        sCheckToothContact( entries, nullptr, problems );
    if ( !hasStagesToCheck( DataModel::lastStageOf( JawType::Unknown ) ) )
        return problems;
    if ( settings.isOn( DataModel::AttachmentCheck::StageRange ) )
        sCheckDegenerateRanges( entries, nullptr, !settings.checkAllProblems, problems );

    return problems;
}

std::vector<std::string> problemLines( const std::vector<Problem>& problems )
{
    std::vector<std::string> texts;
    for ( const auto& problem : problems )
    {
        if ( texts.size() >= cMaxProblemLinesShown )
            break;
        texts.push_back( problem.text );
    }
    if ( problems.size() > cMaxProblemLinesShown )
    {
        texts.push_back(
            fmt::format(
                f_tr( "... and {} more, see the attachments list." ), problems.size() - cMaxProblemLinesShown ) );
    }
    return texts;
}

std::string shortProblemText(
    const std::shared_ptr<DataModel::Attachment>& attachment, const std::vector<Problem>& problems )
{
    if ( !attachment )
        return {};

    for ( const auto& problem : problems )
    {
        const bool ownProblem = problem.attachment.lock() == attachment;
        if ( !ownProblem && problem.otherAttachment.lock() != attachment )
            continue;

        switch ( problem.type )
        {
        case ProblemType::DegenerateRange:
            return s_tr( "Range" );
        case ProblemType::OppositeJawCollision:
            return fmt::format( f_tr( "Opposite jaw (st. {})" ), problem.stageIndex );
        case ProblemType::AttachmentCollision:
            return fmt::format( f_tr( "Attachment (st. {})" ), problem.stageIndex );
        case ProblemType::GingivaCollision:
            return fmt::format( f_tr( "Gingiva (st. {})" ), problem.stageIndex );
        case ProblemType::NoToothContact:
            return s_tr( "No contact" );
        case ProblemType::SunkIntoTooth:
            return s_tr( "Sunk in" );
        case ProblemType::CloseToGum:
            return fmt::format( f_tr( "Close to gum (st. {})" ), problem.stageIndex );
        case ProblemType::CloseToNeighborTooth:
            return fmt::format(
                f_tr( "Close to tooth {} (st. {})" ), toString( problem.otherTid ), problem.stageIndex );
        case ProblemType::CloseToNeighborAttachment:
            return fmt::format(
                f_tr( "Close to attachment of {} (st. {})" ), toString( ownProblem ? problem.otherTid : problem.tid ),
                problem.stageIndex );
        }
    }

    return {};
}

} // namespace AttachmentsCorrectness
