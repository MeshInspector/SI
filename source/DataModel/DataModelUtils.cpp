#include "DataModelUtils.h"

#include "Aligner.h"
#include "Arch.h"
#include "Attachment.h"
#include "Case.h"
#include "CaseObjects.h"
#include "Crown.h"
#include "Crowns.h"
#include "CTTeeth.h"
#include "CTTooth.h"
#include "Event.h"
#include "FakeGingiva.h"
#include "Filler.h"
#include "FillerData.h"
#include "Fillers.h"
#include "Gingiva.h"
#include "GingivaScan.h"
#include "GlobalCoordinateSystem.h"
#include "Jaw.h"
#include "JawPair.h"
#include "JawScan.h"
#include "Nightguard.h"
#include "OriginalScan.h"
#include "Pontic.h"
#include "Pontics.h"
#include "PrintableMatrix.h"
#include "PrintableModel.h"
#include "RealGingiva.h"
#include "SkullBone.h"
#include "SkullVoxels.h"
#include "Stage.h"
#include "StageController.h"
#include "StageGingiva.h"
#include "Stages.h"
#include "Teeth.h"
#include "Veneer.h"
#include "VeneerMinimumThickness.h"
#include "VeneerUnits.h"

#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/XfUtils.h"

#include "Settings/global_config.h"
#include "Utils/Dictionary.h"
#include "Utils/Logs.h"

#include "MRIOExtras/MRCtm.h"
#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRChangeMeshAction.h"
#include "MRMesh/MRIOFormatsRegistry.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRQuaternion.h"
#include "MRMesh/MRSceneRoot.h"

#include <tbb/parallel_for_each.h>

#include <algorithm>
#include <ranges>

namespace
{

// register ctm saver
struct ExportCtmParams
{
    bool packPrimitives;
    int compressionLevel;
    MR::MeshSave::CtmSaveOptions::MeshCompression meshCompression;
    float vertexPrecision;

    MLHELPERS_REFLECTED((packPrimitives)(compressionLevel)(meshCompression)(vertexPrecision))
};

MR::MeshSave::CtmSaveOptions getCtmSaveOptions( const MR::SaveSettings& settings )
{
    const auto& params = MLHelpers::getConfig<ExportCtmParams, "technical.Plugins.Save.ExportCTM">();

    MR::MeshSave::CtmSaveOptions options{ settings };
    options.packPrimitives = params.packPrimitives;
    options.compressionLevel = params.compressionLevel;
    options.meshCompression = params.meshCompression;
    options.vertexPrecision = params.vertexPrecision;
    return options;
}

MR::Expected<void> toCtmEx( const MR::Mesh& mesh, const std::filesystem::path& file, const MR::SaveSettings& settings )
{
    return MR::MeshSave::toCtm( mesh, file, getCtmSaveOptions( settings ) );
}

MR::Expected<void> toCtmEx( const MR::Mesh& mesh, std::ostream& out, const MR::SaveSettings& settings )
{
    return MR::MeshSave::toCtm( mesh, out, getCtmSaveOptions( settings ) );
}

// XfUtils::worldToBasis neither normalizes nor orthogonalizes, so a sheared pair shears every mesh and
// a near-parallel one flattens it. Empty when the two directions are too close to tell apart
std::optional<std::pair<MR::Vector3f, MR::Vector3f>> sOrthonormalFacialOcclusal(
    const MR::Vector3f& facial, const MR::Vector3f& occlusal )
{
    constexpr float cMinSine = 0.05f; // about 3 degrees between the directions

    const float facialLength = facial.length();
    const float occlusalLength = occlusal.length();
    if ( facialLength <= 0.f || occlusalLength <= 0.f )
        return {};
    if ( MR::cross( facial, occlusal ).length() < cMinSine * facialLength * occlusalLength )
        return {};

    const MR::Vector3f occlusalDirection = occlusal / occlusalLength;
    const MR::Vector3f facialDirection =
        ( facial - MR::dot( facial, occlusalDirection ) * occlusalDirection ).normalized();
    return std::make_pair( facialDirection, occlusalDirection );
}

// Global basis of config, which bite jump sliders read, in pair frame where jump is stored: facial forward, occlusal
// up, lateral across them. Pair xf turns axes pair was made with to config ones
MR::AffineXf3f sVirtualBiteAxesInPair( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    return jawPair->xf().inverse() * DataModel::getWorldBasisToGlobalFacialOcclusalBasisTransform();
}

// The final stage of the jaw initStageController sets for the revision
int sRevisionFinalStageIndex( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const bool upperMoves = DataModel::hasTeethMovement( jawPair, JawType::Upper );
    const bool lowerMoves = DataModel::hasTeethMovement( jawPair, JawType::Lower );
    const bool jawMoves = jawType == JawType::Upper ? upperMoves : lowerMoves;
    // moving jaw has tooth with final past initial, so never below final 1
    if ( jawMoves )
        return DataModel::getTeethFinalStageIndex( jawPair, jawType );
    if ( upperMoves || lowerMoves )
        return 0;
    // a retainer is never staged; any other keeps the editable initial/final pair until a jaw is treated
    return jawPair && jawPair->getCaseType() == Utils::CaseType::Retainer ? 0 : 1;
}

MR_ADD_MESH_SAVER( MR::IOFilter( "CTM (.ctm)", "*.ctm" ), toCtmEx, {} )

} // namespace

namespace DataModel
{

const std::shared_ptr<JawPair>& getActiveJawPair()
{
    static std::shared_ptr<JawPair> emptyJawPair = {};
    return ( getJawPairCount() > 0 ) ? getJawPair( Case::instance().getActiveJawPairIndex() ) : emptyJawPair;
}

Utils::CaseType getActiveCaseType()
{
    const auto& jawPair = getActiveJawPair();
    return jawPair ? jawPair->getCaseType() : Utils::CaseType::Orthodontical;
}

void switchJawPair( const int jawPairIndex )
{
    if ( !isCaseOpened() )
        return;

    if ( jawPairIndex < 0 || jawPairIndex >= getJawPairCount() )
        MLHelpers::fatalError( fmt::format( "switchJawPair() : invalid index {}", jawPairIndex ) );

    Case::instance().setActiveJawPairIndex( jawPairIndex );
    DataModel::initStageController( DataModel::getActiveJawPair() );
    DataModel::signal()( { Event::Type::JawPairChanged } );
}

std::vector<JawType> getActiveJawTypes()
{
    return getJawTypes( getActiveJawPair() );
}

std::vector<JawType> getJawTypes( const std::shared_ptr<JawPair>& jawPair )
{
    std::vector<JawType> result;
    result.reserve( 2 );
    // The upper one first, whatever order the children of the pair are in: a caller that walks the jaws
    // of a case walks them in the order the application speaks of them
    for ( const auto& jaw : getJaws( jawPair ) )
        result.push_back( jaw->getJawType() );
    return result;
}

std::vector<JawType> getJawTypesWithGingivaType(
    const std::shared_ptr<JawPair>& jawPair, const GingivaType gingivaType )
{
    std::vector<JawType> jawTypes;
    for ( const auto& jaw : getJaws( jawPair ) )
        if ( jaw->getGingivaType() == gingivaType )
            jawTypes.push_back( jaw->getJawType() );
    return jawTypes;
}

void setJawGingivaType( const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const GingivaType gingivaType )
{
    const auto jaw = getJaw( jawPair, jawType );
    if ( !jaw || jaw->getGingivaType() == gingivaType )
        return;
    jaw->setGingivaType( gingivaType );

    EventDataGingivaTypeChanged eventData{ jawType, gingivaType };
    signal()( { Event::Type::GingivaTypeChanged, &eventData } );
}

void setGingivaBase(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const GingivaBaseSettings& gingivaBase )
{
    const auto jaw = getJaw( jawPair, jawType );
    if ( !jaw || jaw->getGingivaBase() == gingivaBase )
        return;
    jaw->setGingivaBase( gingivaBase );

    EventDataGingivaBaseChanged eventData{ jawType };
    signal()( { Event::Type::GingivaBaseChanged, &eventData } );
}

void takeDeprecatedGingivaBase( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    const auto fakeGingiva = getFakeGingiva( jawPair, jawType );
    if ( !fakeGingiva )
        return;
    const FakeGingivaGeneratorParams generatorParams = fakeGingiva->getGeneratorParams();
    const std::optional<GingivaBaseSettings> deprecatedBase = generatorParams.deprecatedGingivaBase();
    // a jaw that has a base already was given it by an edit in a build that kept both, and the edit is the newer
    if ( const auto jaw = getJaw( jawPair, jawType ); jaw && !jaw->getGingivaBase() && deprecatedBase )
        jaw->setGingivaBase( *deprecatedBase );
    fakeGingiva->setGeneratorParams( generatorParams );
}

void lockRevision( const std::shared_ptr<JawPair>& jawPair, const bool lock )
{
    if ( !jawPair || jawPair->isRevisionLocked() == lock )
        return;
    jawPair->lockRevision( lock );

    EventDataRevisionLockChanged eventData{ .jawPair = jawPair };
    signal()( { Event::Type::RevisionLockChanged, &eventData } );
}

bool isArticulated( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType != JawType::Unknown )
    {
        const auto jaw = getJaw( jawPair, jawType );
        return jaw && jaw->isArticulated();
    }

    const auto jawTypes = getJawTypes( jawPair );
    return std::any_of(
        jawTypes.begin(), jawTypes.end(), [&jawPair]( const JawType type ) { return isArticulated( jawPair, type ); } );
}

void setArticulation( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        jaw->setArticulation( jaw->xf() );
    }
}

void updateJawsPos( bool cbctOn )
{
    const auto& jawPair = DataModel::getActiveJawPair();

    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( const auto jaw = DataModel::getJaw( jawPair, jawType ) )
        {
            jaw->setXf(
                cbctOn ? jaw->getCbctTransform()
                       : getJawTransform( jawPair, jawType, getActiveStageIndex(), isVirtualBiteApplied( jawPair ) ) );
        }
    }
}

MR::AffineXf3f getXfToCbctForJaw( JawType jaw )
{
    const auto& jawObj = DataModel::getJaw( DataModel::getActiveJawPair(), jaw );
    // AI CBCT segmentation places teeth of a jaw without an IO scan with the identity transform
    return jawObj ? jawObj->getCbctTransform() : MR::AffineXf3f();
}

void transformCTTeeth(
    const std::shared_ptr<JawPair>& jawPair, JawType jawType, const MR::AffineXf3f& xf,
    std::vector<std::shared_ptr<MR::HistoryAction>>* historyActions )
{
    for ( const std::shared_ptr<CTTooth>& ctTooth : getCTTeeth( jawPair, jawType ) )
    {
        if ( !ctTooth || !ctTooth->meshPtr() )
            continue;
        if ( historyActions )
            historyActions->push_back( std::make_shared<MR::ChangeMeshPointsAction>( "Transform CT tooth", ctTooth ) );
        ctTooth->varMesh()->transform( xf );
        ctTooth->setDirtyFlags( MR::DIRTY_MESH );
    }
}

bool hasTeethOrCrowns( const std::shared_ptr<JawPair>& jawPair, JawType jawType )
{
    return !getTeeth( jawPair, jawType ).empty() || !getCrowns( jawPair, jawType ).empty();
}

template <typename ObjectT>
std::vector<std::shared_ptr<ObjectT>> getSelectedObjects()
{
    return MR::getAllObjectsInTree<ObjectT>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selected );
}

std::vector<std::shared_ptr<MR::Object>> resetSelectedObjectsInTree()
{
    auto selectedObjects = getSelectedObjects();

    for ( const auto& object : selectedObjects )
        object->select( false );

    return selectedObjects;
}

ResetSelectedObjectsGuard::ResetSelectedObjectsGuard()
{
    savedSelection = resetSelectedObjectsInTree();
}

ResetSelectedObjectsGuard::~ResetSelectedObjectsGuard()
{
    resetSelectedObjectsInTree();

    for ( const auto& object : savedSelection )
        object->select( true );

    savedSelection.clear();
}

std::vector<std::shared_ptr<DataModel::Jaw>> getJaws( const std::shared_ptr<JawPair>& jawPair )
{
    std::vector<std::shared_ptr<DataModel::Jaw>> jaws;
    jaws.reserve( 2 );
    if ( jawPair )
    {
        for ( const auto jawType : { JawType::Upper, JawType::Lower } )
        {
            if ( const auto jaw = DataModel::getJaw( jawPair, jawType ) )
            {
                jaws.push_back( jaw );
            }
        }
    }
    return jaws;
}

std::vector<std::shared_ptr<DataModel::Jaw>> getActiveJaws()
{
    return getJaws( DataModel::getActiveJawPair() );
}

std::vector<std::shared_ptr<DataModel::JawScan>> getActiveJawScans()
{
    return getJawScans( getActiveJaws() );
}

std::set<int> listStagesWithNewAdditiveAttachments(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType /*= JawType::Unknown*/ )
{
    std::set<int> stageIndices;
    for ( const auto& tooth : getTeeth( jawPair, jawType ) )
    {
        for ( const auto& attachment : getAttachments( tooth ) )
        {
            if ( attachment->getVolumeModificationType() != Attachment::VolumeModificationType::VOLUME_ADD )
                continue;

            // an attachment whose range is inverted is available nowhere, its stageStart names no stage
            const int stageStart = attachment->getAvailabilityRange().stageStart;
            if ( attachment->isAvailableOnStage( stageStart ) )
                stageIndices.insert( stageStart );
        }
    }
    return stageIndices;
}

bool isCrownPresented( const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const int stageIndex )
{
    return isToothPresented( jawPair, tid, stageIndex );
}

DentalContainer<std::shared_ptr<Crown>> getCrownsPresented(
    const std::shared_ptr<JawPair>& jawPair, const int stageIndex, const JawType jawType /* = JawType::Unknown*/ )
{
    DentalContainer<std::shared_ptr<Crown>> crowns;
    for ( const std::shared_ptr<Crown>& crown : getCrowns( jawPair, jawType ) )
    {
        const ToothID tid = crown->getToothID();
        if ( isCrownPresented( jawPair, tid, stageIndex ) )
            crowns[tid] = crown;
    }
    return crowns;
}

// Pontics special for teeth extension

DentalBitset getPonticsIds( const std::shared_ptr<JawPair>& jawPair, int stageIndex, const JawType jawType )
{
    DentalBitset dentalBitset;
    const std::vector<JawType> jawTypes = jawType == JawType::Unknown
        ? std::vector<JawType>{ JawType::Upper, JawType::Lower }
        : std::vector<JawType>{ jawType };
    for ( const auto type : jawTypes )
    {
        if ( const auto teethTree = getPonticsTree( jawPair, type ) )
        {
            for ( const auto& child : teethTree->children() )
            {
                if ( const auto tooth = std::dynamic_pointer_cast<Pontic>( child ) )
                {
                    if ( tooth->isPresentOnStage( stageIndex ) )
                        dentalBitset.insert( tooth->getToothID() );
                }
            }
        }
    }
    return dentalBitset;
}

DentalContainer<std::shared_ptr<Tooth>> getTeethAndPontics(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    // exactly these two kinds, not Any: more kinds of teeth may come
    return getTeeth( jawPair, jawType, ExactToothType::Tooth ) | getTeeth( jawPair, jawType, ExactToothType::Pontic );
}

// End Pontics special

std::shared_ptr<Tooth> getSymmetricalTooth( const std::shared_ptr<Tooth>& tooth )
{
    auto teethTree = tooth->parent();
    auto symetricId = tooth->getToothID().symmetric();

    if ( !teethTree )
        return nullptr;

    for ( const auto& child : teethTree->children() )
    {
        if ( const auto t = std::dynamic_pointer_cast<Tooth>( child ) )
        {
            if ( t->getToothID() == symetricId )
                return t;
        }
    }

    return nullptr; // not found
}

DentalContainer<std::shared_ptr<Tooth>> getTeethPresented(
    const std::shared_ptr<JawPair>& jawPair, const int stageIndex, const JawType jawType,
    const ExactToothType toothType )
{
    DentalContainer<std::shared_ptr<Tooth>> teeth;
    for ( const std::shared_ptr<Tooth> tooth : getTeeth( jawPair, jawType, toothType ) )
    {
        if ( isToothPresented( jawPair, tooth->getToothID(), stageIndex ) )
            teeth[tooth->getToothID()] = tooth;
    }
    return teeth;
}

DentalBitset getTeethIdsByStatus(
    const std::shared_ptr<JawPair>& jawPair, const ToothChartStatus status, const JawType jawType,
    ExactToothType toothType )
{
    DentalBitset dentalBitset;
    // SP:: we expect all existing pontics have only status ToothChartStatus::Exist
    for ( const auto id : getTeethIds( jawPair, jawType, toothType ) )
    {
        if ( getToothStatus( jawPair, id ) == status )
            dentalBitset.insert( id );
    }
    return dentalBitset;
}

DentalBitset getTeethIdsPresented(
    const std::shared_ptr<JawPair>& jawPair, const int stageIndex, const JawType jawType,
    const ExactToothType toothType )
{
    DentalBitset dentalBitset;
    for ( const auto id : getTeethIds( jawPair, jawType, toothType ) )
    {
        if ( isToothPresented( jawPair, id, stageIndex ) )
            dentalBitset.insert( id );
    }
    return dentalBitset;
}

DentalBitset getTeethIdsMovable(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, ExactToothType toothType )
{
    DentalBitset dentalBitset;
    if ( needTeeth( toothType ) )
    {
        dentalBitset = getTeethIdsByStatus( jawPair, ToothChartStatus::Exist, jawType );
        dentalBitset = dentalBitset | getTeethIdsByStatus( jawPair, ToothChartStatus::LockedFinPos, jawType );
    }
    if ( needPontics( toothType ) )
    {
        dentalBitset = dentalBitset | getPonticsIds( jawPair, jawType );
    }
    return dentalBitset;
}

DentalBitset getTeethIdsMovableInFinePos(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, ExactToothType toothType )
{
    DentalBitset dentalBitset;
    if ( needTeeth( toothType ) )
    {
        dentalBitset = getTeethIdsByStatus( jawPair, ToothChartStatus::Exist, jawType );
    }
    if ( needPontics( toothType ) )
    {
        DentalBitset ponticsBitset;
        for ( const std::shared_ptr<Pontic> tooth : getPontics( jawPair ) )
        {
            int finalStageIndex = tooth->getStages().getFinalStageIndex();
            if ( tooth->isPresentOnStage( finalStageIndex ) )
                ponticsBitset.set( tooth->getToothID(), true );
        }
        dentalBitset = dentalBitset | ponticsBitset;
    }
    return dentalBitset;
}

bool isToothPresented( const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const int stageIdx )
{
    if ( const auto toothAnyType = getTooth( jawPair, tid ) )
    {
        if ( const auto pontic = std::dynamic_pointer_cast<Pontic>( toothAnyType ) )
        {
            return pontic->isPresentOnStage( stageIdx );
        }
        if ( const auto tooth = std::dynamic_pointer_cast<Tooth>( toothAnyType ) )
        {
            const auto status = getToothStatus( jawPair, tid );
            const auto data = getToothStatusData( jawPair, tid );
            return ToothChart::isToothStatusPresented( status, data, stageIdx );
        }
    }
    return false;
}

std::optional<std::pair<int, int>> getToothPresenceStageRange(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid )
{
    const int count = StageController::instance().count( tid.jawType() );
    if ( count <= 0 )
        return std::nullopt;
    const int lastStage = count - 1;

    const auto status = getToothStatus( jawPair, tid );
    if ( status != ToothChartStatus::NotExist )
    {
        if ( const auto extracted = ToothChart::getToothExtractionStage( status, getToothStatusData( jawPair, tid ) ) )
        {
            if ( extracted.value() <= 0 )
                return std::nullopt;
            return std::make_pair( 0, std::min( extracted.value() - 1, lastStage ) );
        }
        return std::make_pair( 0, lastStage );
    }

    if ( const auto pontic = std::dynamic_pointer_cast<Pontic>( getTooth( jawPair, tid ) ) )
    {
        auto [begin, end] = pontic->getPresenceStages();
        begin = std::clamp( begin, 0, lastStage );
        end = std::clamp( end, 0, lastStage );
        if ( begin > end )
            return std::nullopt;
        return std::make_pair( begin, end );
    }
    return std::nullopt;
}

bool isToothMovable( const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid )
{
    if ( tid.isPontic() && !jawPair->getToothChart().hasStatus( tid ) )
        return true;
    const auto status = getToothStatus( jawPair, tid );
    return status == ToothChartStatus::Exist || status == ToothChartStatus::LockedFinPos;
}

bool isToothMovableInFinePos( const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid )
{
    return getToothStatus( jawPair, tid ) == ToothChartStatus::Exist;
}

ToothID getNextToothIdByStatus(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const ToothChartStatus status,
    ExactToothType toothType )
{
    return getNextToothId( tid, getTeethIdsByStatus( jawPair, status, JawType::Unknown, toothType ) );
}

ToothID getPrevToothIdByStatus(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const ToothChartStatus status,
    ExactToothType toothType )
{
    return getPrevToothId( tid, getTeethIdsByStatus( jawPair, status, JawType::Unknown, toothType ) );
}

ToothID getNextToothPresentedId(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const int stageIndex,
    ExactToothType toothType )
{
    return getNextToothId( tid, getTeethIdsPresented( jawPair, stageIndex, JawType::Unknown, toothType ) );
}

ToothID getPrevToothPresentedId(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const int stageIndex,
    ExactToothType toothType )
{
    return getPrevToothId( tid, getTeethIdsPresented( jawPair, stageIndex, JawType::Unknown, toothType ) );
}

ToothID getNextToothId(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, ExactToothType toothType )
{
    return getNextToothId( tid, getTeethIds( jawPair, JawType::Unknown, toothType ) );
}

ToothID getPrevToothId(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, ExactToothType toothType )
{
    return getPrevToothId( tid, getTeethIds( jawPair, JawType::Unknown, toothType ) );
}

DentalBitset getNeighborTeethIds(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const int stageIndex,
    OppositeNeighborsToInclude oppositeNeighborsToInclude, ExactToothType toothType )
{
    DentalBitset result;

    ToothID nextId = getNextToothPresentedId( jawPair, tid, stageIndex, toothType );
    if ( nextId.isValid() && nextId.jawType() == tid.jawType() )
    {
        result.insert( nextId );
    }

    ToothID prevId = getPrevToothPresentedId( jawPair, tid, stageIndex, toothType );
    if ( prevId.isValid() && prevId.jawType() == tid.jawType() )
    {
        result.insert( prevId );
    }

    if ( oppositeNeighborsToInclude != OppositeNeighborsToInclude::None )
    {
        const ToothID antagonistId = tid.antagonist();
        const JawType antagonistJawType = antagonistId.jawType();

        DentalBitset presentedIds = getTeethIdsPresented( jawPair, stageIndex, antagonistJawType, toothType );
        if ( presentedIds[antagonistId] )
        {
            result.insert( antagonistId );
        }

        int oppositeRadius = 1;
        if ( oppositeNeighborsToInclude == OppositeNeighborsToInclude::Three )
        {
            oppositeRadius = 2;
        }
        else if ( oppositeNeighborsToInclude == OppositeNeighborsToInclude::Five )
        {
            oppositeRadius = 3;
        }

        ToothID nextToAntagonistId = antagonistId;
        ToothID prevToAntagonistId = antagonistId;
        while ( --oppositeRadius )
        {
            nextToAntagonistId = getNextToothId( jawPair, nextToAntagonistId, toothType );
            if ( presentedIds[nextToAntagonistId] )
            {
                if ( nextToAntagonistId.jawType() == antagonistJawType )
                {
                    result.insert( nextToAntagonistId );
                }
            }

            prevToAntagonistId = getPrevToothId( jawPair, prevToAntagonistId, toothType );
            if ( presentedIds[prevToAntagonistId] )
            {
                if ( prevToAntagonistId.jawType() == antagonistJawType )
                {
                    result.insert( prevToAntagonistId );
                }
            }
        }
    }

    return result;
}

MR::Vector3f getReadMesialDirection( const std::shared_ptr<DataModel::Tooth>& tooth )
{
    return ( tooth->getToothID().isLeftSide() ) ? tooth->getMesialDirection() : -tooth->getMesialDirection();
}

ToothChartStatus getToothStatus( const std::shared_ptr<Tooth>& tooth )
{
    const auto& jp = getJawPairFromChild( tooth );
    return getToothStatus( jp, tooth->getToothID() );
}

ToothChartStatus getToothStatus( const std::shared_ptr<JawPair>& jawPair, const ToothID tid )
{
    return jawPair->getToothChart().getStatus( tid );
}

std::optional<ToothChart::StatusData> getToothStatusData( const std::shared_ptr<Tooth>& tooth )
{
    const auto& jp = getJawPairFromChild( tooth );
    return getToothStatusData( jp, tooth->getToothID() );
}

std::optional<ToothChart::StatusData> getToothStatusData( const std::shared_ptr<JawPair>& jawPair, const ToothID tid )
{
    return jawPair->getToothChart().getStatusData( tid );
}

void setToothStatus(
    const std::shared_ptr<Tooth>& tooth, const ToothChartStatus status,
    const std::optional<ToothChart::StatusData>& data )
{
    const auto& tid = tooth->getToothID();
    const auto& jp = getJawPairFromChild( tooth );
    setToothStatus( jp, tid, status, data );
}

void setToothStatus(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const ToothChartStatus status,
    const std::optional<ToothChart::StatusData>& data )
{
    EventDataTeethStatusChanged eventData;
    eventData.oldStatuses[tid] = getToothStatus( jawPair, tid );
    if ( const auto oldData = getToothStatusData( jawPair, tid ) )
        eventData.oldData[tid] = *oldData;

    jawPair->getToothChartRef().setStatus( tid, status, data );
    DataModel::signal()( { Event::Type::TeethStatusChanged, &eventData } );
}

void extractToothOnStage( const std::shared_ptr<JawPair>& jawPair, const ToothID fdi, const int stage )
{
    ToothChart::StatusData data;
    data.extractedOnStage = stage;
    setToothStatus( jawPair, fdi, ToothChartStatus::Extracted, data );
}

std::optional<int> getToothExtractionStage( const std::shared_ptr<JawPair>& jawPair, const ToothID tid )
{
    if ( const auto tooth = getTooth( jawPair, tid ) )
    {
        if ( const auto stage = ToothChart::getToothExtractionStage(
                 getToothStatus( jawPair, tid ), jawPair->getToothChart().getStatusData( tid ) ) )
        {
            return stage.value();
        }
    }
    return {};
}

bool isToothWillBeExtracted( const std::shared_ptr<JawPair>& jawPair, const ToothID fdi, const int stage )
{
    if ( const auto extractionStage = getToothExtractionStage( jawPair, fdi ) )
        return extractionStage.value() < stage;
    return false;
}

MR::Vector3f getJawOcclusalDirectionLocal( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    const auto& globalOcclusalDirection = getGlobalOcclusalDirection();
    return getGlobalFacialOcclusalBasisToJawLocalBasisTransform( jawPair, jawType )
        .linearOnly( jawType == JawType::Lower ? globalOcclusalDirection : -globalOcclusalDirection );
}

MR::Vector3f getJawFacialDirectionLocal( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    const auto& globalFacialDirection = getGlobalFacialDirection();
    return getGlobalFacialOcclusalBasisToJawLocalBasisTransform( jawPair, jawType ).linearOnly( globalFacialDirection );
}

MR::Vector3f getJawOriginLocal( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    return getGlobalFacialOcclusalBasisToJawLocalBasisTransform( jawPair, jawType )( MR::Vector3f() );
}

MR::Vector3f getJawOcclusalDirectionGlobal(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx, const bool withVirtualBiteJump )
{
    const auto toGlobalBasis = getJawGlobalTransform( jawPair, jawType, stageIdx, withVirtualBiteJump );
    return toGlobalBasis.linearOnly( getJawOcclusalDirectionLocal( jawPair, jawType ) );
}

MR::Vector3f getJawFacialDirectionGlobal(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx, const bool withVirtualBiteJump )
{
    const auto toGlobalBasis = getJawGlobalTransform( jawPair, jawType, stageIdx, withVirtualBiteJump );
    return toGlobalBasis.linearOnly( getJawFacialDirectionLocal( jawPair, jawType ) );
}

MR::Vector3f getJawOriginGlobal(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx, const bool withVirtualBiteJump )
{
    const auto toGlobalBasis = getJawGlobalTransform( jawPair, jawType, stageIdx, withVirtualBiteJump );
    return toGlobalBasis( getJawOriginLocal( jawPair, jawType ) );
}

MR::AffineXf3f getWorldBasisToGlobalFacialOcclusalBasisTransform()
{
    static MR::AffineXf3f worldToBasis =
        XfUtils::worldToBasis( getGlobalFacialDirection(), getGlobalOcclusalDirection(), {} );
    return worldToBasis;
}

MR::AffineXf3f getGlobalFacialOcclusalBasisToWorldBasisTransform()
{
    return getWorldBasisToGlobalFacialOcclusalBasisTransform().inverse();
}

MR::AffineXf3f getWorldFacialOcclusalBasisToGlobalFacialOcclusalBasisTransform()
{
    // facial -Y of that frame goes to facial of config
    static MR::AffineXf3f worldToBasis =
        XfUtils::worldToBasis( -getGlobalFacialDirection(), getGlobalOcclusalDirection(), {} );
    return worldToBasis;
}

MR::AffineXf3f getGlobalFacialOcclusalBasisToWorldFacialOcclusalBasisTransform()
{
    return getWorldFacialOcclusalBasisToGlobalFacialOcclusalBasisTransform().inverse();
}

MR::AffineXf3f getJawLocalBasisToGlobalFacialOcclusalBasisTransform(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jawPair->xf() * jaw->getArticulation();
    }

    return jawPair->xf();
}

MR::AffineXf3f getGlobalFacialOcclusalBasisToJawLocalBasisTransform(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    return getJawLocalBasisToGlobalFacialOcclusalBasisTransform( jawPair, jawType ).inverse();
}

MR::AffineXf3f getJawVirtualBiteXf( const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx )
{
    const JawType movingJaw = jawPair->getVirtualBiteMovingJaw();
    if ( movingJaw == jawType )
    {
        std::optional<MR::AffineXf3f> virtualBiteXf;
        if ( stageIdx == StageController::instance().getFinal().index )
            virtualBiteXf = jawPair->getVirtualBiteFinal();
        else
        {
            // Only per-stage modes (initial entry present) read map: FinalStep and AfterFinal keep there just copy of
            // final, under key that may be stale. Mode is not asked here, it reads config on hot path. Map of other
            // stages count is stale (staging changed with no reset), shown as no jump
            const auto& virtualBite = jawPair->getVirtualBite();
            if ( virtualBite.contains( 0 ) &&
                 jawPair->getVirtualBiteNumStages() == StageController::instance().count() )
            {
                if ( const auto it = virtualBite.find( stageIdx ); it != virtualBite.end() )
                    virtualBiteXf = it->second;
            }
        }

        if ( virtualBiteXf )
            return movingJaw == JawType::Lower ? virtualBiteXf->inverse() : *virtualBiteXf;
    }
    return {};
}

VirtualBiteMode getVirtualBiteMode( const std::shared_ptr<JawPair>& jawPair )
{
    if ( const auto& mode = jawPair->getVirtualBiteModeField() )
        return *mode;
    return MLHelpers::getConfig<VirtualBiteMode, "technical.VirtualBiteJump.defaultMode">();
}

bool hasVirtualBiteStages( const VirtualBiteMode mode )
{
    return mode == VirtualBiteMode::PerStage || mode == VirtualBiteMode::PerStageWithoutFinal;
}

bool isVirtualBiteApplied( const std::shared_ptr<JawPair>& jawPair )
{
    if ( !jawPair->isVirtualBiteJumpEnabled() )
        return false;
    return getVirtualBiteMode( jawPair ) != VirtualBiteMode::AfterFinal || jawPair->isOnBiteJumpStage();
}

bool hasBiteJumpStage( const std::shared_ptr<JawPair>& jawPair )
{
    if ( !jawPair || !jawPair->isVirtualBiteJumpEnabled() )
        return false;
    const bool computed = !jawPair->getVirtualBite().empty() || jawPair->getVirtualBiteFinal();
    return computed && getVirtualBiteMode( jawPair ) == VirtualBiteMode::AfterFinal;
}

bool isVirtualBiteStagesStale( const std::shared_ptr<JawPair>& jawPair )
{
    return jawPair->getVirtualBite().contains( 0 ) &&
        jawPair->getVirtualBiteNumStages() != StageController::instance().count();
}

bool hasVirtualBiteShift( const std::shared_ptr<JawPair>& jawPair )
{
    const MR::AffineXf3f identity;
    if ( const auto& final = jawPair->getVirtualBiteFinal(); final && *final != identity )
        return true;
    if ( isVirtualBiteStagesStale( jawPair ) )
        return false;
    return std::ranges::any_of(
        jawPair->getVirtualBite(), [&identity]( const auto& entry ) { return entry.second != identity; } );
}

XfUtils::TransformValues getVirtualBiteValues( const std::shared_ptr<JawPair>& jawPair, const int stageIdx )
{
    // Jump is stored in pair frame; conjugated by global basis put there, it reads along config axes
    return XfUtils::extractXf(
        XfUtils::toReferenceBasis(
            sVirtualBiteAxesInPair( jawPair ),
            getJawVirtualBiteXf( jawPair, jawPair->getVirtualBiteMovingJaw(), stageIdx ) ) );
}

void setVirtualBiteValues(
    const std::shared_ptr<JawPair>& jawPair, const int stageIdx, const XfUtils::TransformValues& values )
{
    // Back from config axes to pair frame jump is stored in, see getVirtualBiteValues
    setMovingJawVirtualBiteXf(
        jawPair, stageIdx,
        XfUtils::fromReferenceBasis( sVirtualBiteAxesInPair( jawPair ), XfUtils::loadXf( values ) ) );
}

void setMovingJawVirtualBiteXf(
    const std::shared_ptr<JawPair>& jawPair, const int stageIdx, const MR::AffineXf3f& movingJawXf )
{
    // Stored as move of upper jaw, see getJawVirtualBiteXf
    const MR::AffineXf3f biteXf =
        jawPair->getVirtualBiteMovingJaw() == JawType::Lower ? movingJawXf.inverse() : movingJawXf;

    const auto& stageController = StageController::instance();
    if ( stageIdx == stageController.getFinal().index )
    {
        jawPair->setVirtualBiteFinal( biteXf );
        return;
    }
    // Stale map shows no stage, so it starts anew for present staging with this stage alone
    if ( isVirtualBiteStagesStale( jawPair ) )
        jawPair->setVirtualBite(
            { .stages = { { 0, MR::AffineXf3f() } },
              .numStages = stageController.count(),
              .final = jawPair->getVirtualBiteFinal(),
              .mode = jawPair->getVirtualBiteModeField() } );
    jawPair->setVirtualBiteStage( stageIdx, biteXf );
}

MR::AffineXf3f getJawTransform(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx, const bool withVirtualBiteJump )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        auto transform = jaw->getArticulation();
        // Bite jump is computed on articulated jaws, so it moves them after articulation
        if ( withVirtualBiteJump )
            transform = getJawVirtualBiteXf( jawPair, jawType, stageIdx ) * transform;

        return transform;
    }
    return {};
}

MR::AffineXf3f getJawGlobalTransform(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx, const bool withVirtualBiteJump )
{
    return jawPair->xf() * getJawTransform( jawPair, jawType, stageIdx, withVirtualBiteJump );
}

MR::AffineXf3f getJawWorldTransform(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx, const bool withVirtualBiteJump )
{
    return getGlobalFacialOcclusalBasisToWorldBasisTransform() *
        getJawGlobalTransform( jawPair, jawType, stageIdx, withVirtualBiteJump );
}

MR::AffineXf3f getJawWorldFacialOcclusalTransform(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx, const bool withVirtualBiteJump )
{
    return getGlobalFacialOcclusalBasisToWorldFacialOcclusalBasisTransform() *
        getJawGlobalTransform( jawPair, jawType, stageIdx, withVirtualBiteJump );
}

MR::AffineXf3f getBasisToGlobalFacialOcclusalBasisTransform(
    const MR::Vector3f& directionMapToY, const MR::Vector3f& directionMapToZ, const MR::Vector3f& basisOrigin )
{
    return getWorldBasisToGlobalFacialOcclusalBasisTransform() *
        XfUtils::worldToBasis( directionMapToY, directionMapToZ, basisOrigin ).inverse();
}

std::optional<GlobalDentalOrientation> findGlobalDentalOrientation(
    const DentalContainer<MR::Vector3f>& teethCenters, const JawType jawType )
{
    GlobalDentalOrientation out;

    if ( teethCenters.count() < 3 )
    {
        Logs::error( "Not enough teeth ( {} < 3 ) to detect global occlusial and facial axis", teethCenters.count() );
        return std::nullopt;
    }

    out.center = std::accumulate(
                     teethCenters.begin(), teethCenters.end(), MR::Vector3f(),
                     []( MR::Vector3f&& summ, const MR::Vector3f& add )
                     {
                         summ += add;
                         return std::move( summ );
                     } ) /
        static_cast<float>( teethCenters.count() );

    out.occlusialDirection = std::accumulate(
                                 teethCenters.begin(), teethCenters.end(), MR::PointAccumulator(),
                                 []( MR::PointAccumulator&& accumulator, const MR::Vector3f& point )
                                 {
                                     accumulator.addPoint( point );
                                     return std::move( accumulator );
                                 } )
                                 .getBestPlanef()
                                 .n.normalized();
    {
        auto toothIt = jawType == JawType::Upper ? teethCenters.range().begin() : teethCenters.rangeReversed().begin();
        // position of first tooth int direction from right jaw side to left jaw side
        const auto firstPoint = ( toothIt++ ).value();
        // position of second tooth int direction from right jaw side to left jaw side
        const auto secondPoint = toothIt.value();
        auto toothIt2 = jawType == JawType::Upper ? teethCenters.rangeReversed().begin() : teethCenters.range().begin();
        // position of last tooth int direction from right jaw side to left jaw side
        const auto lastPoint = toothIt2.value();
        const auto firstToSecond = secondPoint - firstPoint;
        const auto firstToLast = lastPoint - firstPoint;

        if ( MR::dot( out.occlusialDirection, MR::cross( firstToSecond, firstToLast ) ) < 0.0f )
        { // Normal of jaw plane is in opposite direction with occlusial axis
            out.occlusialDirection = -out.occlusialDirection;
        }
    }

    MR::PointAccumulator facialLineAccum;
    for ( const auto tid : DentalBitset::Presets::quadrantTeeth(
              jawType == JawType::Upper ? JawQuadrant::UpperLeft : JawQuadrant::LowerLeft ) )
    {
        const auto symmetricTid = tid.symmetric();
        if ( teethCenters.index()[tid] && teethCenters.index()[symmetricTid] )
        {
            facialLineAccum.addPoint( ( teethCenters[tid] + teethCenters[symmetricTid] ) * 0.5f );
        }
    }

    if ( !facialLineAccum.valid() )
    {
        Logs::error( "Failed to find facial direction because there are not enough symmetrical pairs of teeth" );
        return std::nullopt;
    }
    else
    {
        MR::Vector3f facialLineUnprojected = facialLineAccum.getBestLinef().d;
        out.facialDirection = ( facialLineUnprojected -
                                MR::dot( facialLineUnprojected, out.occlusialDirection ) * out.occlusialDirection )
                                  .normalized();
    }

    MR::Vector3f mostFacialPoint =
        std::min_element(
            teethCenters.begin(), teethCenters.end(),
            []( const DentalContainer<MR::Vector3f>::ConstRefWithId& a,
                const DentalContainer<MR::Vector3f>::ConstRefWithId& b ) { return a.id().number() < b.id().number(); } )
            .value();

    if ( MR::dot( out.facialDirection, mostFacialPoint - out.center ) < 0.0f )
    {
        out.facialDirection = -out.facialDirection;
    }

    return out;
}

MR::Expected<MR::AffineXf3f> computeAffineTransformToDefaultFacialOcclusalAxis(
    const MR::Vector3f& currentFacialDirection, const MR::Vector3f& currentOcclusalDirection,
    const MR::Vector3f& center )
{
    const auto directions = sOrthonormalFacialOcclusal( currentFacialDirection, currentOcclusalDirection );
    if ( !directions )
    {
        return MR::unexpected(
            fmt::format(
                "facial ( {}, {}, {} ) and occlusal ( {}, {}, {} ) directions make no basis", currentFacialDirection.x,
                currentFacialDirection.y, currentFacialDirection.z, currentOcclusalDirection.x,
                currentOcclusalDirection.y, currentOcclusalDirection.z ) );
    }

    // From basis of case, centered on its center, to basis of config
    return getBasisToGlobalFacialOcclusalBasisTransform( directions->first, directions->second, center );
}

MR::Expected<MR::AffineXf3f> transformJawPairToDefaultFacialOcclusalAxis(
    const std::shared_ptr<JawPair>& jawPair, const MR::Vector3f& currentFacialDirection,
    const MR::Vector3f& currentOcclusalDirection, const MR::Vector3f& center )
{
    if ( !jawPair )
        return MR::unexpected( std::string( "no jaw pair" ) );

    // The meshes are transformed in place and no history is written, so a transform that cannot be undone
    // is refused before anything is baked into them, and the pair is left saying it has no axes yet
    const auto xfToApply =
        computeAffineTransformToDefaultFacialOcclusalAxis( currentFacialDirection, currentOcclusalDirection, center );
    if ( !xfToApply )
        return MR::unexpected( xfToApply.error() );

    const MR::Vector3f& defaultGlobalFacialDirection = DataModel::getGlobalFacialDirection();
    const MR::Vector3f& defaultGlobalOcclusalDirection = DataModel::getGlobalOcclusalDirection();

    jawPair->setGlobalFacialOcclusalDirections( defaultGlobalFacialDirection, defaultGlobalOcclusalDirection );

    const MR::AffineXf3f xf = *xfToApply;

    for ( const auto jawType : DataModel::getJawTypes( jawPair ) )
    {
        if ( const auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
        {
            jawScan->varMesh()->transform( xf );
            jawScan->setDirtyFlags( MR::DIRTY_MESH );
            jawScan->applyXfToTeethAreaPoints( xf );
        }
        if ( const auto originalScan = DataModel::getOriginalScan( jawPair, jawType ) )
            originalScan->addBakedXf( xf );
        if ( const auto gingivaScan = DataModel::getGingivaScan( jawPair, jawType ) )
        {
            gingivaScan->varMesh()->transform( xf );
            gingivaScan->setDirtyFlags( MR::DIRTY_MESH );
            gingivaScan->applyXfToRealGingivaTrimline( xf );
        }

        if ( const auto bone = DataModel::getSkullBone( jawPair, jawType ) )
        {
            bone->varMesh()->transform( xf );
            bone->setDirtyFlags( MR::DIRTY_MESH );
        }
        transformCTTeeth( jawPair, jawType, xf );

        if ( const auto jaw = DataModel::getJaw( jawPair, jawType ) )
        {
            if ( DataModel::getCBCT( jawPair ) ) // No not write anything if no CBCT
            {
                jaw->setCbctTransform( jaw->getCbctTransform() * xf.inverse() );
            }
        }
    }

    for ( const auto& crownObject : DataModel::getCrowns( jawPair ) )
    {
        ( *crownObject )->varMesh()->transform( xf );
        ( *crownObject )->setDirtyFlags( MR::DIRTY_MESH );
    }

    for ( const std::shared_ptr<Tooth>& tooth : DataModel::getTeeth( jawPair ) )
    {
        if ( !tooth || !tooth->meshPtr() )
            continue;
        // updateAnatomicalBasis before mesh transform: makeRigidXf() path uses vertex positions in pre-xf space.
        // Tooth::updateAnatomicalBasis skips normalizing zero axes (avoids NaN).
        tooth->updateAnatomicalBasis( xf );
        tooth->varMesh()->transform( xf );
        tooth->setDirtyFlags( MR::DIRTY_MESH );
    }

    return xf;
}

bool isCaseOpened()
{
    return hasJawPairs();
}

bool isCaseOpenedFromCMS()
{
    return isCaseOpened() && DataModel::Case::instance().isFromCMS();
}

bool isCaseLocked()
{
    return Case::instance().isLocked();
}

bool hasTeethMovement( const std::shared_ptr<JawPair>& jawPair, const JawType jawType /* = JawType::Unknown */ )
{
    for ( const std::shared_ptr<Tooth>& tooth : getTeethPresented( jawPair, INT_MAX, jawType ) )
    {
        if ( tooth->getStages().getInitialXf() != tooth->getStages().getFinalXf() )
            return true;
    }
    return false;
}

void initStageController( const std::shared_ptr<JawPair>& jawPair, const bool saveSelectedStage, const bool sendSignal )
{
    auto& stageController = StageController::instance();
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
        (void)stageController.setFinal( { sRevisionFinalStageIndex( jawPair, jawType ) }, jawType );

    if ( !saveSelectedStage )
    {
        (void)stageController.switchTo( { 0 }, sendSignal ); // TODO: process potential error
    }
    if ( stageController.getActive().index >= stageController.count() )
    {
        (void)stageController.switchTo( stageController.getFinal(), sendSignal ); // TODO: process potential error
    }
}

const std::string& getRevisionNamePrefix()
{
    return MLHelpers::getConfig<std::string, "clinical.Revisions.prefixName">();
}

DentalBitset getChangedPresentedStatusTeethIds(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int stageIndex,
    const EventDataTeethStatusChanged& eventData )
{
    // collect changed teeth ids
    DentalBitset changedIds;
    for ( const auto& it : eventData.oldStatuses )
    {
        const auto tid = it.id();
        // dirty this
        std::optional<DataModel::ToothChart::StatusData> data;
        if ( eventData.oldData.contains( tid ) )
            data = eventData.oldData.at( tid );

        const auto oldStatusPresented = DataModel::ToothChart::isToothStatusPresented( *it, data, stageIndex );
        if ( DataModel::isToothPresented( jawPair, tid, stageIndex ) != oldStatusPresented )
        {
            changedIds.insert( tid );
        }
    }
    return changedIds;
}

DentalBitset getChangedPresentedStatusTeethIds(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int stageIndex, const EventDataStageChanged& eventData,
    const ExactToothType toothType )
{
    // collect changed teeth ids
    DentalBitset changedIds;
    for ( const auto tid : getTeethIds( jawPair, JawType::Unknown, toothType ) )
    {
        const auto oldStatusPresented = DataModel::isToothPresented( jawPair, tid, eventData.oldStage.index );
        if ( DataModel::isToothPresented( jawPair, tid, stageIndex ) != oldStatusPresented )
        {
            changedIds.insert( tid );
        }
    }
    return changedIds;
}

bool isBuccalAttachment( const DataModel::Attachment& attachment )
{
    if ( auto tooth = dynamic_cast<const DataModel::Tooth*>( attachment.parent() ) )
    {
        MR::AffineXf3f xfFromShape = attachment.getXfFromShape();
        assert( xfFromShape == attachment.xf() );

        auto buccal = tooth->getBuccalDirection();
        auto center = tooth->getOrigin();

        auto attachmentCenter = xfFromShape( attachment.meshPtr()->getBoundingBox().center() );
        auto dir = attachmentCenter - center;
        return MR::dot( buccal, dir ) > 0.f;
    }
    return false;
}

DataModel::Attachment::ConnectionType attachmentConnectionType( const DataModel::Attachment& attachment )
{
    return isBuccalAttachment( attachment ) ? DataModel::Attachment::ConnectionType::Buccal
                                            : DataModel::Attachment::ConnectionType::Lingual;
}

std::string crownObjectName( ToothID tid )
{
    return "Crown " + std::to_string( tid.fdi() );
}

std::string toothObjectName( ToothID tid )
{
    return "Tooth " + std::to_string( tid.fdi() );
}

std::string ponticObjectName( ToothID tid )
{
    return std::string( Pontic::TypeName() ) + " " + std::to_string( tid.linkedFdi() );
}

std::unordered_map<StageAndJaw, std::shared_ptr<Aligner>> getAlignersMap(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int fromStage, const int toStage )
{
    std::unordered_map<StageAndJaw, std::shared_ptr<Aligner>> result;
    for ( const auto& stage : getStageMap( jawPair, jawType, fromStage, toStage ) )
    {
        if ( auto aligner = stage.second->find<Aligner>() )
            result[stage.first] = aligner;
    }
    return result;
}

std::unordered_map<StageAndJaw, std::shared_ptr<Fillers>> getFillersMap(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int fromStage, const int toStage )
{
    std::unordered_map<StageAndJaw, std::shared_ptr<Fillers>> result;
    for ( const auto& stage : getStageMap( jawPair, jawType, fromStage, toStage ) )
    {
        if ( auto fillers = stage.second->find<Fillers>() )
            result[stage.first] = fillers;
    }
    return result;
}

std::unordered_map<StageAndJaw, std::shared_ptr<PrintableMatrix>> getPrintableMatricesMap(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int fromStage, const int toStage )
{
    std::unordered_map<StageAndJaw, std::shared_ptr<PrintableMatrix>> result;
    for ( const auto& stage : getStageMap( jawPair, jawType, fromStage, toStage ) )
    {
        if ( auto printableMatrix = stage.second->find<PrintableMatrix>() )
            result[stage.first] = printableMatrix;
    }
    return result;
}

std::unordered_map<StageAndJaw, std::shared_ptr<PrintableModel>> getPrintableModelsMap(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int fromStage, const int toStage )
{
    std::unordered_map<StageAndJaw, std::shared_ptr<PrintableModel>> result;
    for ( const auto& stage : getStageMap( jawPair, jawType, fromStage, toStage ) )
    {
        if ( auto printableModel = stage.second->findExactChild<PrintableModel>() )
            result[stage.first] = printableModel;
    }
    return result;
}

std::unordered_map<StageAndJaw, std::shared_ptr<StageGingiva>> getStageGingivaMap(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int fromStage, const int toStage )
{
    std::unordered_map<StageAndJaw, std::shared_ptr<StageGingiva>> result;
    for ( const auto& stage : getStageMap( jawPair, jawType, fromStage, toStage ) )
    {
        if ( auto stageGingiva = stage.second->find<StageGingiva>() )
            result[stage.first] = stageGingiva;
    }
    return result;
}

std::unordered_map<StageAndJaw, std::shared_ptr<Stage>> getStageMap(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int fromStage, const int toStage )
{
    std::unordered_map<StageAndJaw, std::shared_ptr<Stage>> result;
    for ( const auto js : listStagesAndJaws( jawPair, jawType, fromStage, toStage ) )
    {
        if ( auto stage = getStage( jawPair, js ) )
        {
            result[js] = stage;
        }
    }

    return result;
}

std::vector<StageAndJaw> listStagesAndJaws(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int fromStage, const int toStage )
{
    std::vector<StageAndJaw> combination;

    auto jawTypes = getJawTypes( jawPair );
    if ( jawType != JawType::Unknown )
    {
        jawTypes.erase(
            std::remove_if( jawTypes.begin(), jawTypes.end(), [jawType]( const JawType jt ) { return jt != jawType; } ),
            jawTypes.end() );
    }

    int stageIndex = std::max( fromStage, 0 );
    int lastStage =
        toStage < 0 ? ( fromStage < 0 ? StageController::instance().getFinal().index : fromStage ) : toStage;

    do
    {
        for ( JawType jt : jawTypes )
        {
            auto& comb = combination.emplace_back();
            // workaround to deal with macOS complilation. Is fails when initialization arguments
            // are passed into emplace_back directly
            // [todo] - investigate why
            comb.jawType = jt;
            comb.stageIndex = stageIndex;
        }
    }
    while ( ++stageIndex <= lastStage );

    return combination;
}

namespace
{

ToothID applyMapping( const DentalContainer<ToothID>& mapping, ToothID id )
{
    return id.isValid() && mapping.index()[id] ? mapping[id] : id;
}

template <typename T>
DentalContainer<T> remapContainer( const DentalContainer<T>& src, const DentalContainer<ToothID>& mapping )
{
    DentalContainer<T> dst;
    for ( const auto id : src.index() )
        dst[applyMapping( mapping, id )] = src[id];
    return dst;
}

DentalContainer<ToothID> completePermutation( const DentalContainer<ToothID>& mapping )
{
    DentalContainer<ToothID> permutation = mapping;
    DentalBitset range;
    for ( const auto from : mapping.index() )
        range.insert( mapping[from] );
    const DentalBitset displaced = range - mapping.index();
    const DentalBitset vacated = mapping.index() - range;
    std::vector<ToothID> vacatedVec;
    for ( const auto id : vacated )
        vacatedVec.push_back( id );
    size_t i = 0;
    for ( const auto id : displaced )
        permutation[id] = vacatedVec[i++];
    return permutation;
}

ToothPairId remapPair( const DentalContainer<ToothID>& permutation, const ToothPairId& pair )
{
    auto a = applyMapping( permutation, pair.toothId );
    auto b = applyMapping( permutation, pair.nextToothId );
    if ( b < a )
        std::swap( a, b );
    return { a, b };
}

// The copy being written is not in the scene, and may be written off the main thread: nobody is told of what is
// attached to it, unlike addStageGingiva.
void sAttachToCopy(
    const std::shared_ptr<JawPair>& copy, const StageAndJaw& stageAndJaw, std::shared_ptr<StageGingiva> stageGingiva )
{
    auto stage = getStage( copy, stageAndJaw );
    if ( !stage )
        stage = makeStage( copy, stageAndJaw );
    if ( !stage )
    {
        Logs::error( "Cannot bake StageGingiva: stage not found or created for {}", toString( stageAndJaw ) );
        return;
    }
    if ( const auto existing = stage->find<StageGingiva>() )
    {
        existing->detachFromParent();
        existing->removeAllChildren();
    }
    stage->addChild( std::move( stageGingiva ) );
}

// The crowns carried over by newToOld, each its largest part, with no face in two crowns.
void sAssociateCrownsFaces( PrintableModelRegions& regions, const MR::Mesh& mesh, const MR::FaceMap& newToOld )
{
    DentalContainer<MR::FaceBitSet> newCrownsFaces;
    for ( const auto& it : regions.crowns )
    {
        newCrownsFaces[it.id()]; // initialize to calculate by parallel
    }

    tbb::parallel_for_each(
        regions.crowns.begin(), regions.crowns.end(), [&newCrownsFaces, &newToOld]( const auto& crownFaces )
        { newCrownsFaces[crownFaces.id()] = GeometryUtils::findNewFaces( newToOld, crownFaces.value() ); } );

    MR::FaceBitSet checkedCrownsFaces, intersectionFaces;
    // in case of crowding it is possible that not only "notationally" neighbor crowns will be adjacent
    for ( MR::FaceBitSet& crownFaces : newCrownsFaces )
    {
        crownFaces = GeometryUtils::getLargestPartByArea( mesh, crownFaces );
        intersectionFaces |= ( checkedCrownsFaces & crownFaces );
        checkedCrownsFaces |= crownFaces;
    }

    for ( const auto& crownFacesIt : newCrownsFaces )
    {
        regions.crowns[crownFacesIt.id()] = crownFacesIt.value() - intersectionFaces;
    }
}

// The live gingiva of the model the copy's jaw shows, which a preview may have set apart from the live jaw's.
std::shared_ptr<Gingiva> sGingivaShownByCopy(
    const std::shared_ptr<JawPair>& source, const std::shared_ptr<JawPair>& target, const JawType jawType )
{
    std::shared_ptr<Gingiva> gingiva = getGingiva( source, jawType );
    const auto sourceJaw = getJaw( source, jawType );
    const auto targetJaw = getJaw( target, jawType );
    if ( sourceJaw && targetJaw && targetJaw->getGingivaType() != sourceJaw->getGingivaType() )
    {
        if ( targetJaw->getGingivaType() == GingivaType::RealGingiva )
            gingiva = getRealGingiva( source, jawType );
        else if ( targetJaw->getGingivaType() == GingivaType::FakeGingiva )
            gingiva = getFakeGingiva( source, jawType );
    }
    return gingiva;
}

} // namespace

MR::Expected<void> validateRenumbering(
    const std::shared_ptr<JawPair>& jawPair, const DentalContainer<ToothID>& mapping )
{
    if ( !jawPair )
        return MR::unexpected( "JawPair is null." );
    if ( mapping.index().empty() )
        return {};

    JawType jawType = JawType::Unknown;
    DentalBitset range;
    for ( const auto from : mapping.index() )
    {
        if ( !from.isValid() )
            return MR::unexpected( fmt::format( "Mapping source {} is not a valid tooth ID.", from.fdi() ) );
        const ToothID to = mapping[from];
        if ( !to.isValid() )
            return MR::unexpected( fmt::format( "Mapping target for source {} is not a valid tooth ID.", from.fdi() ) );
        if ( from.jawType() != to.jawType() )
            return MR::unexpected(
                fmt::format( "Source {} and target {} belong to different jaws.", from.fdi(), to.fdi() ) );
        if ( from.bitIndex() != to.bitIndex() )
            return MR::unexpected(
                fmt::format( "Source {} and target {} are in different tooth layers.", from.fdi(), to.fdi() ) );
        if ( jawType == JawType::Unknown )
            jawType = from.jawType();
        else if ( from.jawType() != jawType )
            return MR::unexpected( "Mapping entries span more than one jaw; renumber one jaw per call." );
        if ( range[to] )
            return MR::unexpected( fmt::format( "Two mapping entries share the target {}.", to.fdi() ) );
        range.insert( to );
    }

    const auto domain = mapping.index();
    // DentalBitset indexes by the full ToothID (toothIndex + bitIndex), so a layer-1 pontic and a
    // layer-0 tooth at the same position are different bits. Convert pontic IDs to their layer-0
    // equivalents so that a mapping target is rejected when it would land on a pontic's position.
    auto existingTeeth = getCrownsIds( jawPair, jawType ) | getTeethIds( jawPair, jawType );
    for ( const auto ponticId : getTeethIds( jawPair, jawType, ExactToothType::Pontic ) )
        existingTeeth.insert( ToothID::fromToothIndexAndBitIndex( ponticId.toothIndex(), 0 ) );
    const auto collisions = range & ( existingTeeth - domain );
    if ( !collisions.empty() )
        return MR::unexpected(
            fmt::format(
                "Target {} collides with an existing tooth not in the mapping domain.", collisions.firstId().fdi() ) );

    return {};
}

MR::Expected<void> renumberTeeth( const std::shared_ptr<JawPair>& jawPair, const DentalContainer<ToothID>& mapping )
{
    auto validation = validateRenumbering( jawPair, mapping );
    if ( !validation )
        return validation;
    if ( mapping.index().empty() )
        return {};

    const JawType jawType = mapping.index().firstId().jawType();
    const DentalBitset domain = mapping.index();
    DentalBitset range;
    for ( const auto from : domain )
        range.insert( mapping[from] );
    const auto permutation = completePermutation( mapping );

    std::map<ToothPairId, std::map<int, float>> newIpr;
    for ( const auto& [pairId, stages] : jawPair->getIPR() )
        newIpr[remapPair( permutation, pairId )] = stages;

    auto newStageRestrictions = remapContainer( jawPair->getStageRestrictions(), permutation );
    auto newTreatmentRestrictions = remapContainer( jawPair->getTreatmentRestrictions(), permutation );

    auto trimline = jawPair->getScallopedTrimlineParams();
    trimline.toothMiddleOffsetsLingual = remapContainer( trimline.toothMiddleOffsetsLingual, permutation );
    trimline.toothMiddleOffsetsBuccal = remapContainer( trimline.toothMiddleOffsetsBuccal, permutation );
    trimline.interproximalOffsetsLingual = remapContainer( trimline.interproximalOffsetsLingual, permutation );
    trimline.interproximalOffsetsBuccal = remapContainer( trimline.interproximalOffsetsBuccal, permutation );

    const auto& oldChart = jawPair->getToothChart();
    ToothChart newChart;
    for ( const auto id : oldChart.statusIndex() )
        newChart.setStatus( applyMapping( permutation, id ), oldChart.getStatus( id ), oldChart.getStatusData( id ) );

    EventDataTeethStatusChanged statusEventData;
    const auto affected = domain | range;
    for ( const auto id : affected )
    {
        statusEventData.oldStatuses[id] = oldChart.getStatus( id );
        if ( const auto data = oldChart.getStatusData( id ) )
            statusEventData.oldData[id] = *data;
    }

    jawPair->setIPR( std::move( newIpr ) );
    jawPair->setStageRestrictions( newStageRestrictions );
    jawPair->setTreatmentRestrictions( newTreatmentRestrictions );
    jawPair->setScallopedTrimlineParams( std::move( trimline ) );
    jawPair->setToothChart( std::move( newChart ) );

    const auto crowns = getCrowns( jawPair, jawType );
    for ( const auto id : crowns.index() )
    {
        const auto newId = applyMapping( permutation, id );
        crowns[id]->setToothID( newId );
        crowns[id]->setName( crownObjectName( newId ) );
    }

    const auto teeth = getTeeth( jawPair, jawType );
    for ( const auto id : teeth.index() )
    {
        const auto newId = applyMapping( permutation, id );
        teeth[id]->setToothID( newId );
        teeth[id]->setName( toothObjectName( newId ) );
    }

    const auto ctTeeth = getCTTeeth( jawPair, jawType );
    for ( const auto id : ctTeeth.index() )
        ctTeeth[id]->setToothID( applyMapping( permutation, id ) );

    const auto pontics = getPontics( jawPair, jawType );
    for ( const auto id : pontics.index() )
    {
        const auto& pontic = pontics[id];
        const auto prevId = pontic->getPrevNeighborId();
        if ( prevId.isValid() )
            pontic->setPrevNeighborId( applyMapping( permutation, prevId ) );
        const auto nextId = pontic->getNextNeighborId();
        if ( nextId.isValid() )
            pontic->setNextNeighborId( applyMapping( permutation, nextId ) );
        const auto layer0 = ToothID::fromToothIndexAndBitIndex( id.toothIndex(), 0 );
        const auto newLayer0 = applyMapping( permutation, layer0 );
        const auto newId = ToothID::fromToothIndexAndBitIndex( newLayer0.toothIndex(), id.bitIndex() );
        pontic->setToothID( newId );
        pontic->setName( ponticObjectName( newId ) );
    }

    if ( const auto jawScan = getJawScan( jawPair, jawType ) )
    {
        jawScan->setTeethArea( remapContainer( jawScan->getTeethArea(), permutation ) );
        auto pts = jawScan->getTeethAreaPointsVec();
        for ( auto& [verts, tid] : pts )
            tid = applyMapping( permutation, tid );
        jawScan->setTeethAreaPointsVec( std::move( pts ) );
    }

    for ( const auto& [stageAndJaw, model] : getPrintableModelsMap( jawPair, jawType ) )
    {
        auto regions = model->getRegions();
        regions.attachments = remapContainer( regions.attachments, permutation );
        regions.crowns = remapContainer( regions.crowns, permutation );
        model->setRegions( regions );
    }

    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        std::map<std::string, std::string> fillerRenameMap;
        for ( const auto& fillerData : getFillerDataObjects( jaw ) )
        {
            const ToothPairId oldPair = fillerData->getToothPairId();
            const ToothPairId newPair = remapPair( permutation, oldPair );
            fillerRenameMap[fillerObjectName( oldPair.toothId, oldPair.nextToothId, true )] =
                fillerObjectName( newPair.toothId, newPair.nextToothId, true );
            fillerRenameMap[fillerObjectName( oldPair.toothId, oldPair.nextToothId, false )] =
                fillerObjectName( newPair.toothId, newPair.nextToothId, false );
            fillerData->setToothPairId( newPair );
        }
        for ( const auto& [stageAndJaw, fillers] : getFillersMap( jawPair, jawType ) )
        {
            for ( const auto& child : fillers->children() )
            {
                if ( const auto filler = std::dynamic_pointer_cast<Filler>( child ) )
                {
                    if ( const auto it = fillerRenameMap.find( filler->name() ); it != fillerRenameMap.end() )
                        filler->setName( it->second );
                }
            }
        }
    }

    if ( const auto& analysis = jawPair->getOverbiteOverjetAnalysis() )
    {
        auto remapped = *analysis;
        remapped.upperTooth = applyMapping( permutation, remapped.upperTooth );
        remapped.lowerTooth = applyMapping( permutation, remapped.lowerTooth );
        jawPair->setOverbiteOverjetAnalysis( remapped );
    }

    DataModel::signal()( { Event::Type::TeethStatusChanged, &statusEventData } );
    if ( !jawPair->getIPR().empty() )
    {
        EventDataTeethChanged iprEventData{ affected };
        DataModel::signal()( { Event::Type::IPR_Changed, &iprEventData } );
    }

    return {};
}

int bakeStageGingivas(
    const std::shared_ptr<JawPair>& source, const std::shared_ptr<JawPair>& target, const bool isRealTime )
{
    int lastStage = 0;
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
        lastStage = std::max( lastStage, sRevisionFinalStageIndex( source, jawType ) );

    int baked = 0;
    for ( const JawType jawType : getJawTypes( source ) )
    {
        const auto gingiva = sGingivaShownByCopy( source, target, jawType );
        if ( !gingiva )
            continue;

        // the stages of this revision, not of the one open: without bounds the list follows the StageController
        for ( const auto& stageAndJaw : listStagesAndJaws( source, jawType, 0, lastStage ) )
        {
            auto gingivaRes = gingiva->generatePerStageMesh( stageAndJaw.stageIndex, isRealTime );
            if ( !gingivaRes )
            {
                Logs::warn(
                    "StageGingiva: cannot generate gingiva for {} ({}); skipping this stage.", toString( stageAndJaw ),
                    gingivaRes.error() );
                continue;
            }

            // Stage/Stages are identity-xf containers, so the gingiva's local xf reproduces its world placement
            sAttachToCopy(
                target, stageAndJaw,
                makeStageGingiva( std::move( gingivaRes->mesh ), gingiva->xf(), stageAndJaw.stageIndex ) );
            ++baked;
        }
    }
    return baked;
}

PrintableModelRegions remapPrintableModelRegions(
    PrintableModelRegions regions, const MR::Mesh& oldMesh, const MR::Mesh& newMesh, const PrintableModelType type,
    const float additionalAssociationDistance )
{
    const float maxDistance = PrintableModel::getMeshAssociationMaxDistance() + additionalAssociationDistance;
    const MR::FaceMap newToOld = GeometryUtils::associateMeshFaces( oldMesh, newMesh, maxDistance );

    MR::FaceBitSet attachmentsFaces;
    for ( auto attachmentIt : regions.attachments )
    {
        if ( attachmentIt->any() )
        {
            MR::FaceBitSet& attachmentFaces = *attachmentIt;
            attachmentFaces = GeometryUtils::findNewFaces( newToOld, attachmentFaces );
            attachmentsFaces |= attachmentFaces;
        }
    }

    sAssociateCrownsFaces( regions, newMesh, newToOld );

    MR::FaceBitSet crownsFaces;
    for ( auto crownIt : regions.crowns )
    {
        if ( crownIt->any() )
        {
            crownsFaces |= *crownIt;
            *crownIt -= attachmentsFaces; // EK: by design !!
        }
    }

    if ( regions.fillers.any() )
    {
        regions.fillers = GeometryUtils::findNewFaces( newToOld, regions.fillers );
        regions.fillers -= crownsFaces;
        // regions.fillers -= attachmentsFaces; // EK: I'm not sure
    }

    if ( regions.interproximal.any() )
    {
        regions.interproximal = GeometryUtils::findNewFaces( newToOld, regions.interproximal );
        regions.interproximal -= crownsFaces;
        // regions.interproximal -= attachmentsFaces; // EK: I'm not sure
    }

    if ( regions.bottom.any() )
    {
        regions.bottom = GeometryUtils::findNewFaces( newToOld, regions.bottom );
        if ( type == PrintableModelType::Solid )
        {
            GeometryUtils::floodFillHolesExceptLargestInsideRegion( newMesh, regions.bottom );
        }
    }

    if ( regions.inner.any() )
    {
        regions.inner = GeometryUtils::findNewFaces( newToOld, regions.inner );
        regions.inner -= regions.bottom;
        regions.inner = GeometryUtils::getLargestPartByArea( newMesh, regions.inner ); // for flood-fill-holes
        GeometryUtils::floodFillHolesExceptLargestInsideRegion( newMesh, regions.inner );
    }

    if ( regions.labelOnGingiva.any() )
        regions.labelOnGingiva = GeometryUtils::findNewFaces( newToOld, regions.labelOnGingiva );

    if ( regions.labelOnTooth.any() )
        regions.labelOnTooth = GeometryUtils::findNewFaces( newToOld, regions.labelOnTooth );

    if ( regions.fixtureBase.any() )
        regions.fixtureBase = GeometryUtils::findNewFaces( newToOld, regions.fixtureBase );

    if ( regions.fixtureLabels.any() )
        regions.fixtureLabels = GeometryUtils::findNewFaces( newToOld, regions.fixtureLabels );

    return regions;
}

std::vector<MR::Vector3f> projectTrimlinePoints( std::vector<MR::Vector3f> points, const MR::Mesh& mesh )
{
    for ( auto& point : points )
        point = mesh.findClosestPoint( point ).proj.point;
    return points;
}

} // namespace DataModel
