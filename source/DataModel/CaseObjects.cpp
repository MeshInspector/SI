#include "CaseObjects.h"

#include "Aligner.h"
#include "Arch.h"
#include "Attachment.h"
#include "Case.h"
#include "Crown.h"
#include "Crowns.h"
#include "CTTeeth.h"
#include "CTTooth.h"
#include "DataModelUtils.h"
#include "Event.h"
#include "FakeGingiva.h"
#include "Filler.h"
#include "FillerData.h"
#include "Fillers.h"
#include "Gingiva.h"
#include "GingivaScan.h"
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
#include "StaticGingiva.h"
#include "Teeth.h"
#include "Veneer.h"
#include "VeneerMinimumThickness.h"
#include "VeneerUnits.h"

#include "Utils/Logs.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneRoot.h"

#include <ranges>

namespace
{

void sortJawChildren( const std::shared_ptr<DataModel::Jaw>& jaw )
{
    auto originalScan = jaw->find<DataModel::OriginalScan>();
    auto jawScan = jaw->find<DataModel::JawScan>();
    auto gingivaScan = jaw->find<DataModel::GingivaScan>();
    auto gingiva = jaw->find<DataModel::Gingiva>();
    auto crowns = jaw->find<DataModel::Crowns>();
    auto teeth = jaw->find<DataModel::Teeth>();
    auto pontics = jaw->find<DataModel::Pontics>();
    if ( originalScan )
        jaw->removeChild( originalScan );
    if ( jawScan )
        jaw->removeChild( jawScan );
    if ( gingivaScan )
        jaw->removeChild( gingivaScan );
    if ( gingiva )
        jaw->removeChild( gingiva );
    if ( crowns )
        jaw->removeChild( crowns );
    if ( teeth )
        jaw->removeChild( teeth );
    if ( pontics )
        jaw->removeChild( pontics );

    const auto childrenRest = jaw->children(); // make copy of rest children
    jaw->removeAllChildren();

    if ( originalScan )
        jaw->addChild( originalScan );
    if ( jawScan )
        jaw->addChild( jawScan );
    if ( gingivaScan )
        jaw->addChild( gingivaScan );
    if ( gingiva )
        jaw->addChild( gingiva );
    if ( crowns )
        jaw->addChild( crowns );
    if ( teeth )
        jaw->addChild( teeth );
    if ( pontics )
        jaw->addChild( pontics );
    for ( const auto& child : childrenRest )
        jaw->addChild( child );
}

// Attaches child to parent and tells the subscribers it has arrived.
bool sAddChildAndSignal( MR::Object& parent, std::shared_ptr<MR::Object> child )
{
    if ( !parent.addChild( child ) )
        return false;

    EventDataObjectAdded eventData{ std::move( child ) };
    DataModel::signal()( { Event::Type::ObjectAdded, &eventData } );
    return true;
}

// Tells the subscribers the object has left the scene; the event holds it alive.
void sSignalRemoved( const std::shared_ptr<MR::Object>& object )
{
    EventDataObjectRemoved eventData{ object };
    DataModel::signal()( { Event::Type::ObjectRemoved, &eventData } );
}

// Detaches the object, signals, then breaks up its subtree: a subscriber finds the object out of the scene and
// can still walk what went with it.
void sRemoveAndSignal( const std::shared_ptr<MR::Object>& object )
{
    object->detachFromParent();
    sSignalRemoved( object );
    object->removeAllChildren();
}

// Its zero stage stays with it, so an undo puts the same gingiva back; false when the jaw had none.
bool sDetachRealGingiva( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const auto gingiva = DataModel::getRealGingiva( jawPair, jawType );
    if ( !gingiva )
        return false;
    gingiva->detachFromParent();
    sSignalRemoved( gingiva );
    return true;
}

void sSignalRealGingivaChanged( const JawType jawType, const bool deformerOnly = false )
{
    EventDataRealGingivaChanged eventData{ .jawType = jawType, .deformerOnly = deformerOnly };
    DataModel::signal()( { Event::Type::RealGingivaChanged, &eventData } );
}

} // namespace

namespace DataModel
{

std::shared_ptr<Aligner> makeAligner( AlignerGeometry geometry, const StageAndJaw& stageAndJaw )
{
    auto aligner = std::make_shared<Aligner>();
    aligner->setName( "Aligner " + toString( stageAndJaw ) );
    aligner->setMesh( std::make_shared<MR::Mesh>( std::move( geometry.mesh ) ) );
    aligner->setXf( geometry.xf );
    aligner->setMeshProtectedPropertyType( MeshProtectedPropertyType::Region ); // before setRegions()
    aligner->setRegions( { .inner = std::move( geometry.inner ) } );
    return aligner;
}

void addAligner(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw, const std::shared_ptr<Aligner>& aligner )
{
    auto stage = getStage( jawPair, stageAndJaw );
    if ( !stage )
    {
        stage = makeStage( jawPair, stageAndJaw );
        if ( !stage )
        {
            Logs::error( "Cannot add Aligner: stage not found or created" );
            return;
        }
    }
    if ( auto existingAligner = stage->find<Aligner>() )
    {
        Logs::warn(
            "Aligner already exists in stage {} for jaw type {}", stageAndJaw.stageIndex,
            toString( stageAndJaw.jawType ) );
        sRemoveAndSignal( existingAligner );
    }
    sAddChildAndSignal( *stage, aligner );
}

void removeAligner( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    if ( auto stage = getStage( jawPair, stageAndJaw ) )
    {
        if ( auto aligner = stage->find<Aligner>() )
        {
            sRemoveAndSignal( aligner );
        }
    }
}

std::shared_ptr<Aligner> getAligner( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    if ( auto stage = getStage( jawPair, stageAndJaw ) )
    {
        return stage->find<Aligner>();
    }
    return nullptr;
}

bool addArch( const std::shared_ptr<JawPair>& jawPair, const std::shared_ptr<Arch>& arch, const JawType jawType )
{
    removeArch( jawPair, jawType );

    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        if ( !addJawChild( jaw, arch ) )
        {
            return false;
        }
        return true;
    }

    return false;
}

void removeArch( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto arch = getArch( jawPair, jawType ) )
    {
        sRemoveAndSignal( arch );
    }
}

std::shared_ptr<Arch> getArch( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<Arch>();
    }
    return {}; // not found
}

std::shared_ptr<Attachment> makeAttachment( AttachmentGeometry geometry )
{
    // locked and fully protected: tool moves it, not the user dragging
    auto attachment = std::make_shared<Attachment>();
    attachment->setMesh( std::move( geometry.mesh ) );
    attachment->setName( Attachment::TypeName() );
    attachment->setFlatShading( true );
    attachment->setShapeName( geometry.shapeName );
    attachment->setLibraryName( geometry.libraryName );
    attachment->setAutoActivator( geometry.autoActivator );
    attachment->setCheckExceptions( geometry.checkExceptions );
    attachment->setXf( geometry.xf );
    attachment->setLocked( true );
    attachment->setMeshProtectedPropertyType( MeshProtectedPropertyType::Full );
    attachment->setVolumeModificationType( geometry.volumeModificationType );
    return attachment;
}

bool addAttachment( const std::shared_ptr<Tooth>& tooth, std::shared_ptr<Attachment> attachment )
{
    // tooth may have more than one attachment
    return sAddChildAndSignal( *tooth, std::move( attachment ) );
}

void removeAttachment( std::shared_ptr<Attachment> attachment )
{
    if ( attachment )
    {
        sRemoveAndSignal( attachment );
    }
}

std::vector<std::shared_ptr<Attachment>> getAttachments( const std::shared_ptr<Tooth>& tooth )
{
    auto attachments = tooth->children() |
        std::views::transform( []( const std::shared_ptr<MR::Object>& obj )
                               { return std::dynamic_pointer_cast<Attachment>( obj ); } ) |
        std::views::filter( []( const std::shared_ptr<Attachment>& ptr ) { return ptr != nullptr; } );
    return { attachments.begin(), attachments.end() };
}

bool addCrown( const std::shared_ptr<JawPair>& jawPair, std::shared_ptr<Crown> crown )
{
    removeCrown( jawPair, crown->getToothID() );
    const auto jawType = crown->getToothID().jawType();
    std::shared_ptr<Crowns> crownsTree = getCrownsTree( jawPair, jawType );
    if ( !crownsTree )
    {
        if ( const auto jaw = getJaw( jawPair, jawType ) )
        {
            crownsTree = std::make_shared<Crowns>();
            crownsTree->setName( "Crowns" );
            if ( !addJawChild( jaw, crownsTree ) )
            {
                crownsTree.reset();
            }
        }
    }
    if ( crownsTree )
    {
        return sAddChildAndSignal( *crownsTree, std::move( crown ) );
    }

    return false;
}

void removeCrown( const std::shared_ptr<JawPair>& jawPair, const ToothID tid )
{
    if ( auto crown = getCrown( jawPair, tid ) )
    {
        sRemoveAndSignal( crown );
        if ( const auto crownsTree = getCrownsTree( jawPair, tid.jawType() ) )
        {
            if ( crownsTree->children().empty() )
                removeCrownsTree( jawPair, tid.jawType() );
        }
    }
}

void removeCrownsTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto crownsTree = getCrownsTree( jawPair, jawType ) )
    {
        sRemoveAndSignal( crownsTree );
    }
}

std::shared_ptr<Crown> getCrown( const std::shared_ptr<JawPair>& jawPair, const ToothID tid )
{
    if ( const auto crownsTree = getCrownsTree( jawPair, tid.jawType() ) )
    {
        for ( const auto& child : crownsTree->children() )
        {
            if ( const auto crown = std::dynamic_pointer_cast<Crown>( child ) )
            {
                if ( crown->getToothID() == tid )
                    return crown;
            }
        }
    }
    return {}; // not found
}

DentalContainer<std::shared_ptr<Crown>> getCrowns(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType /* = JawType::Unknown*/ )
{
    DentalContainer<std::shared_ptr<Crown>> crowns;
    const std::vector<JawType> jawTypes = jawType == JawType::Unknown
        ? std::vector<JawType>{ JawType::Upper, JawType::Lower }
        : std::vector<JawType>{ jawType };
    for ( const auto type : jawTypes )
    {
        if ( const auto crownsTree = getCrownsTree( jawPair, type ) )
        {
            for ( const auto& child : crownsTree->children() )
            {
                if ( auto crown = std::dynamic_pointer_cast<Crown>( child ) )
                {
                    crowns[crown->getToothID()] = crown;
                }
            }
        }
    }
    return crowns;
}

bool hasCrowns( const std::shared_ptr<JawPair>& jawPair )
{
    return hasCrowns( jawPair, JawType::Upper ) || hasCrowns( jawPair, JawType::Lower );
}

bool hasCrowns( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType == JawType::Unknown )
        return hasCrowns( jawPair );

    if ( const auto crownTree = getCrownsTree( jawPair, jawType ) )
    {
        for ( const auto& child : crownTree->children() )
        {
            if ( const auto crown = std::dynamic_pointer_cast<Crown>( child ) )
            {
                return true;
            }
        }
    }
    return false; // no crowns
}

DentalBitset getCrownsIds( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    DentalBitset dentalBitset;
    const std::vector<JawType> jawTypes = jawType == JawType::Unknown
        ? std::vector<JawType>{ JawType::Upper, JawType::Lower }
        : std::vector<JawType>{ jawType };
    for ( const auto type : jawTypes )
    {
        if ( const auto crownsTree = getCrownsTree( jawPair, type ) )
        {
            for ( const auto& child : crownsTree->children() )
            {
                if ( const auto crown = std::dynamic_pointer_cast<Crown>( child ) )
                {
                    dentalBitset.insert( crown->getToothID() );
                }
            }
        }
    }
    return dentalBitset;
}

std::shared_ptr<Crowns> getCrownsTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<Crowns>();
    }
    return {}; // not found
}

bool addCTTooth( const std::shared_ptr<JawPair>& jawPair, std::shared_ptr<CTTooth> tooth )
{
    removeCTTooth( jawPair, tooth->getToothID() );
    const auto jawType = tooth->getToothID().jawType();

    std::shared_ptr<CTTeeth> teethTree = getCTTeethTree( jawPair, jawType );
    if ( !teethTree )
    {
        if ( const auto jaw = getJaw( jawPair, jawType ) )
        {
            teethTree = std::make_shared<CTTeeth>();
            teethTree->setName( "CTTeeth" );
            if ( !addJawChild( jaw, teethTree ) )
            {
                teethTree.reset();
            }
        }
    }
    if ( teethTree )
    {
        return sAddChildAndSignal( *teethTree, std::move( tooth ) );
    }

    return false;
}

void removeCTTooth( const std::shared_ptr<JawPair>& jawPair, const ToothID tid )
{
    if ( auto tooth = getCTTooth( jawPair, tid ) )
    {
        sRemoveAndSignal( tooth );

        if ( const auto teethTree = getCTTeethTree( jawPair, tid.jawType() ) )
        {
            if ( teethTree->children().empty() )
                removeTeethTree( jawPair, tid.jawType() );
        }
    }
}

void removeCTTeethTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto ctTeethTree = getCTTeethTree( jawPair, jawType ) )
    {
        sRemoveAndSignal( ctTeethTree );
    }
}

std::shared_ptr<CTTooth> getCTTooth( const std::shared_ptr<JawPair>& jawPair, const ToothID tid )
{
    if ( const auto teethTree = getCTTeethTree( jawPair, tid.jawType() ) )
    {
        for ( const auto& child : teethTree->children() )
        {
            if ( const auto tooth = std::dynamic_pointer_cast<CTTooth>( child ) )
            {
                if ( tooth->getToothID() == tid )
                    return tooth;
            }
        }
    }
    return {}; // not found
}

DentalContainer<std::shared_ptr<CTTooth>> getCTTeeth(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType /* = JawType::Unknown*/ )
{
    DentalContainer<std::shared_ptr<CTTooth>> teeth;
    const std::vector<JawType> jawTypes = jawType == JawType::Unknown
        ? std::vector<JawType>{ JawType::Upper, JawType::Lower }
        : std::vector<JawType>{ jawType };
    for ( const auto type : jawTypes )
    {
        if ( const auto teethTree = getCTTeethTree( jawPair, type ) )
        {
            for ( const auto& child : teethTree->children() )
            {
                if ( auto tooth = std::dynamic_pointer_cast<CTTooth>( child ) )
                {
                    teeth[tooth->getToothID()] = tooth;
                }
            }
        }
    }
    return teeth;
}

bool hasCTTeeth( const std::shared_ptr<JawPair>& jawPair )
{
    return hasCTTeeth( jawPair, JawType::Upper ) || hasCTTeeth( jawPair, JawType::Lower );
}

bool hasCTTeeth( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType == JawType::Unknown )
        return hasCTTeeth( jawPair );

    if ( const auto teethTree = getCTTeethTree( jawPair, jawType ) )
    {
        for ( const auto& child : teethTree->children() )
        {
            if ( const auto tooth = std::dynamic_pointer_cast<CTTooth>( child ) )
            {
                return true;
            }
        }
    }
    return false; // no teeth
}

std::shared_ptr<DataModel::CTTeeth> getCTTeethTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<CTTeeth>();
    }
    return {}; // not found
}

bool addFakeGingiva(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<FakeGingiva> gingiva )
{
    removeFakeGingiva( jawPair, jawType );
    assert( gingiva );
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return addJawChild( jaw, gingiva );
    }
    return false;
}

void removeFakeGingiva( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto gingiva = getFakeGingiva( jawPair, jawType ) )
    {
        sRemoveAndSignal( gingiva );
    }
}

std::shared_ptr<FakeGingiva> getFakeGingiva( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<FakeGingiva>();
    }
    return {}; // not found
}

std::string fillerObjectName( ToothID first, ToothID second, bool manual )
{
    return manual ? fmt::format( "ManualFiller_{}-{}", first.fdi(), second.fdi() )
                  : fmt::format( "{}-{}", toString( first ), toString( second ) );
}

std::shared_ptr<Filler> makeFiller( FillerGeometry geometry )
{
    // the export writes the fillers under these names
    auto filler = std::make_shared<Filler>();
    filler->setName( fillerObjectName( geometry.first, geometry.second, geometry.manual ) );
    filler->setMesh( std::make_shared<MR::Mesh>( std::move( geometry.mesh ) ) );
    return filler;
}

std::shared_ptr<Fillers> makeFillers( std::vector<FillerGeometry> geometries, const StageAndJaw& stageAndJaw )
{
    auto fillers = std::make_shared<Fillers>();
    fillers->setName( "Fillers " + toString( stageAndJaw ) );
    for ( auto& geometry : geometries )
        fillers->addChild( makeFiller( std::move( geometry ) ) );
    return fillers;
}

void addFillers(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw, const std::shared_ptr<Fillers>& fillers )
{
    auto stage = getStage( jawPair, stageAndJaw );
    if ( !stage )
    {
        stage = makeStage( jawPair, stageAndJaw );
        if ( !stage )
        {
            Logs::error( "Cannot add Fillers: stage not found or created" );
            return;
        }
    }
    if ( auto existingFillers = stage->find<Fillers>() )
    {
        Logs::warn(
            "Fillers already exist in stage {} for jaw type {}", stageAndJaw.stageIndex,
            toString( stageAndJaw.jawType ) );
        sRemoveAndSignal( existingFillers );
    }
    sAddChildAndSignal( *stage, fillers );
}

void removeFillers( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    if ( auto stage = getStage( jawPair, stageAndJaw ) )
    {
        if ( auto fillers = stage->find<Fillers>() )
        {
            sRemoveAndSignal( fillers );
        }
    }
}

std::shared_ptr<Fillers> getFillers( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    auto stage = getStage( jawPair, stageAndJaw );
    if ( !stage )
        return nullptr;

    return stage->find<Fillers>();
}

bool addFillerData( const std::shared_ptr<Jaw>& jaw, std::shared_ptr<FillerData> fillerData )
{
    return sAddChildAndSignal( *jaw, std::move( fillerData ) );
}

std::vector<std::shared_ptr<FillerData>> getFillerDataObjects( const std::shared_ptr<Jaw>& jaw )
{
    std::vector<std::shared_ptr<FillerData>> objs;
    for ( auto child : jaw->children() )
    {
        if ( std::shared_ptr<FillerData> fillerData = std::dynamic_pointer_cast<FillerData>( child ) )
        {
            objs.emplace_back( std::move( fillerData ) );
        }
    }

    return objs;
}

bool addGingiva( const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<Gingiva> gingiva )
{
    removeGingiva( jawPair, jawType );
    assert( gingiva );
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return addJawChild( jaw, gingiva );
    }
    return false;
}

bool removeGingiva(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType,
    std::optional<std::string_view> name /*= std::nullopt*/ )
{
    if ( auto gingiva = getGingiva( jawPair, jawType, name ) )
    {
        sRemoveAndSignal( gingiva );
        return true;
    }
    return false;
}

std::shared_ptr<Gingiva> getGingiva(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType,
    std::optional<std::string_view> name /*= std::nullopt*/ )
{
    const auto jaw = getJaw( jawPair, jawType );
    if ( !jaw )
        return {}; // not found

    if ( name )
        return jaw->find<Gingiva>( *name );

    // both models may sit in the scene at once, so the jaw's own type says which one is the gingiva
    switch ( jaw->getGingivaType() )
    {
    case GingivaType::RealGingiva:
        return jaw->find<RealGingiva>(); // no fallback: an unbuilt real gingiva is no gingiva, not the stale fake one
    case GingivaType::FakeGingiva:
        if ( const auto fakeGingiva = jaw->find<FakeGingiva>() )
            return fakeGingiva;
        break;
    case GingivaType::FixedTrimLineGingiva:
        if ( const auto staticGingiva = jaw->find<StaticGingiva>() )
            return staticGingiva;
        break;
    }
    // cases saved before the type existed keep whatever gingiva they have, and none of them has a real one
    for ( const auto& child : jaw->children() )
        if ( auto gingiva = std::dynamic_pointer_cast<Gingiva>( child );
             gingiva && !std::dynamic_pointer_cast<RealGingiva>( gingiva ) )
            return gingiva;
    return {}; // not found
}

std::shared_ptr<GingivaScan> makeGingivaScan( MR::Mesh mesh )
{
    auto gingivaScan = std::make_shared<GingivaScan>();
    gingivaScan->setName( "GingivaScan" );
    gingivaScan->setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    gingivaScan->setMeshProtectedPropertyType( MeshProtectedPropertyType::Topology );
    return gingivaScan;
}

bool addGingivaScan(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<GingivaScan> gingivaScan )
{
    removeGingivaScan( jawPair, jawType );
    assert( gingivaScan );
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return addJawChild( jaw, gingivaScan );
    }
    return false;
}

void removeGingivaScan( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto gingivaScan = getGingivaScan( jawPair, jawType ) )
        sRemoveAndSignal( gingivaScan );
}

std::shared_ptr<GingivaScan> getGingivaScan( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<GingivaScan>();
    }
    return {}; // not found
}

std::shared_ptr<RealGingiva> makeRealGingiva(
    RealGingivaGeometry geometry, const GingivaDeformerType deformerType, const DeformerParams& deformerParams )
{
    auto zeroStage = std::make_shared<ZeroStageGingiva>();
    zeroStage->setGeometry( std::move( geometry ) );

    auto gingiva = std::make_shared<RealGingiva>();
    gingiva->setName( "Real Gingiva" );
    gingiva->setDeformerType( deformerType );
    gingiva->setDeformerParams( deformerParams );
    gingiva->addChild( std::move( zeroStage ) );
    return gingiva;
}

bool addRealGingiva(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<RealGingiva> gingiva )
{
    assert( gingiva );
    sDetachRealGingiva( jawPair, jawType );
    const auto jaw = getJaw( jawPair, jawType );
    const bool added = jaw && addJawChild( jaw, std::move( gingiva ) );
    sSignalRealGingivaChanged( jawType );
    return added;
}

void removeRealGingiva( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( sDetachRealGingiva( jawPair, jawType ) )
        sSignalRealGingivaChanged( jawType );
}

void setRealGingivaDeformerType(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const GingivaDeformerType deformerType )
{
    const auto realGingiva = getRealGingiva( jawPair, jawType );
    if ( !realGingiva || realGingiva->getDeformerType() == deformerType )
        return;
    realGingiva->setDeformerType( deformerType );
    sSignalRealGingivaChanged( jawType, true );
}

void setRealGingivaDeformerParams(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const DeformerParams& deformerParams )
{
    const auto realGingiva = getRealGingiva( jawPair, jawType );
    if ( !realGingiva || realGingiva->getDeformerParams() == deformerParams )
        return;
    realGingiva->setDeformerParams( deformerParams );
    sSignalRealGingivaChanged( jawType, true );
}

std::shared_ptr<RealGingiva> getRealGingiva( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<RealGingiva>();
    }
    return {}; // not found
}

bool hasZeroStageGingiva( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    const auto realGingiva = getRealGingiva( jawPair, jawType );
    const auto zeroStage = realGingiva ? realGingiva->getZeroStage() : nullptr;
    return zeroStage && zeroStage->meshPtr();
}

bool setZeroStageGeometry(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, RealGingivaGeometry geometry )
{
    const auto realGingiva = getRealGingiva( jawPair, jawType );
    const auto zeroStage = realGingiva ? realGingiva->getZeroStage() : nullptr;
    if ( !zeroStage )
        return false;
    zeroStage->setGeometry( std::move( geometry ) );
    sSignalRealGingivaChanged( jawType );
    return true;
}

bool setRealGingivaTrimline(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::optional<RealGingivaTrimline> trimline )
{
    const auto gingivaScan = getGingivaScan( jawPair, jawType );
    if ( !gingivaScan )
        return false;
    if ( trimline )
        gingivaScan->setRealGingivaTrimline( std::move( *trimline ) );
    else
        gingivaScan->resetRealGingivaTrimline();
    EventDataRealGingivaTrimlineChanged eventData{ jawType };
    signal()( { Event::Type::RealGingivaTrimlineChanged, &eventData } );
    return true;
}

std::optional<RealGingivaTrimline> getRealGingivaTrimline(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    const auto gingivaScan = getGingivaScan( jawPair, jawType );
    return gingivaScan ? gingivaScan->getRealGingivaTrimline() : std::nullopt;
}

bool addJawChild( const std::shared_ptr<Jaw>& jaw, std::shared_ptr<MR::Object> object )
{
    if ( jaw->addChild( object ) )
    {
        sortJawChildren( jaw );

        EventDataObjectAdded eventData{ std::move( object ) };
        signal()( { Event::Type::ObjectAdded, &eventData } );

        return true;
    }
    return false;
}

std::shared_ptr<Jaw> getJaw( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawPair )
    {
        for ( const auto& child : jawPair->children() )
        {
            if ( auto res = std::dynamic_pointer_cast<Jaw>( child ) )
            {
                if ( res->getJawType() == jawType )
                    return res;
            }
        }
    }
    return {}; // not found
}

namespace
{

template <typename ObjectT>
std::shared_ptr<ObjectT> sGetObjectFromChild( const std::shared_ptr<MR::Object>& objInCase )
{
    if ( !objInCase )
        return {};
    auto objectRawPtr = objInCase->parent();
    while ( objectRawPtr )
    {
        if ( auto jaw = dynamic_cast<ObjectT*>( objectRawPtr ) )
        {
            return std::dynamic_pointer_cast<ObjectT>( jaw->getSharedPtr() );
        }
        objectRawPtr = objectRawPtr->parent();
    }
    return {};
}

} // namespace

std::shared_ptr<Jaw> getJawFromChild( const std::shared_ptr<MR::Object>& objInCase )
{
    return sGetObjectFromChild<Jaw>( objInCase );
}

const std::shared_ptr<JawPair>& getJawPair( const int index )
{
    return Case::instance().getJawPair( index );
}

std::shared_ptr<DataModel::JawPair> getJawPairFromChild( const std::shared_ptr<MR::Object>& objInCase )
{
    if ( const auto jawPair = sGetObjectFromChild<JawPair>( objInCase ) )
    {
        return jawPair;
    }
    return getActiveJawPair();
}

const std::shared_ptr<JawPair>& getJawPairByRevisionName( const std::string& revisionName )
{
    static std::shared_ptr<JawPair> emptyJawPair = {};
    if ( revisionName.empty() )
        return emptyJawPair;
    for ( const auto& jawPair : Case::instance().getJawPairs() )
    {
        if ( jawPair->getRevisionName() == revisionName )
            return jawPair;
    }
    return emptyJawPair;
}

const std::shared_ptr<JawPair>& getJawPairByUid( const std::string& uid )
{
    static std::shared_ptr<JawPair> emptyJawPair = {};
    if ( uid.empty() )
        return emptyJawPair;
    for ( const auto& jawPair : Case::instance().getJawPairs() )
    {
        if ( jawPair->getUid() == uid )
            return jawPair;
    }
    return emptyJawPair;
}

int getJawPairCount()
{
    return Case::instance().getJawPairCount();
}

int getJawPairIndex( const std::shared_ptr<JawPair>& jawPair )
{
    if ( !jawPair )
        return -1;

    for ( int index = 0; index < getJawPairCount(); ++index )
    {
        if ( jawPair == DataModel::getJawPair( index ) )
            return index;
    }
    return -1;
}

bool isMainJawPair( const std::shared_ptr<JawPair>& jawPair )
{
    return jawPair && !jawPair->getUid().empty() && Case::instance().getMainJawPairUid() == jawPair->getUid();
}

bool hasJawPairs()
{
    return Case::instance().hasJawPairs();
}

std::shared_ptr<JawScan> getJawScan( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<JawScan>();
    }
    return {}; // not found
}

std::vector<std::shared_ptr<DataModel::JawScan>> getJawScans( const std::vector<std::shared_ptr<DataModel::Jaw>>& jaws )
{
    std::vector<std::shared_ptr<DataModel::JawScan>> scans;
    scans.reserve( 2 );
    for ( const auto& jaw : jaws )
    {
        if ( !jaw )
        {
            continue;
        }
        if ( auto scan = jaw->find<JawScan>() )
        {
            scans.push_back( scan );
        }
    }
    return scans;
}

std::shared_ptr<DataModel::Library> getLibraryFromScene()
{
    auto& children = MR::SceneRoot::getSharedPtr()->children();

    auto it = std::find_if(
        children.begin(), children.end(),
        []( const auto& child ) { return std::dynamic_pointer_cast<DataModel::Library>( child ) != nullptr; } );

    return ( it != children.end() ) ? std::dynamic_pointer_cast<DataModel::Library>( *it ) : nullptr;
}

bool addNightguard(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<Nightguard> nightguard )
{
    removeNightguard( jawPair, jawType );
    assert( nightguard );
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return addJawChild( jaw, nightguard );
    }
    return false;
}

void removeNightguard( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto nightguard = getNightguard( jawPair, jawType ) )
    {
        sRemoveAndSignal( nightguard );
    }
}

std::shared_ptr<Nightguard> getNightguard( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<Nightguard>();
    }
    return {};
}

std::shared_ptr<OriginalScan> getOriginalScan( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<OriginalScan>();
    }
    return {}; // not found
}

std::shared_ptr<Pontic> getPontic( const std::shared_ptr<JawPair>& jawPair, const ToothID& tid )
{
    if ( !tid.isPontic() )
        return {};
    return std::dynamic_pointer_cast<Pontic>( getTooth( jawPair, tid ) );
}

bool addPontic( const std::shared_ptr<JawPair>& jawPair, std::shared_ptr<Pontic> pontic )
{
    removePontic( jawPair, pontic->getToothID() );
    const auto jawType = pontic->getJawType();
    std::shared_ptr<Pontics> teethTree = getPonticsTree( jawPair, jawType );
    if ( !teethTree )
    {
        if ( const auto jaw = getJaw( jawPair, jawType ) )
        {
            teethTree = std::make_shared<Pontics>();
            teethTree->setName( "Pontics" );
            if ( !addJawChild( jaw, teethTree ) )
            {
                teethTree.reset();
            }
        }
    }
    if ( teethTree )
    {
        return sAddChildAndSignal( *teethTree, std::move( pontic ) );
    }

    return false;
}

void removePontic( const std::shared_ptr<JawPair>& jawPair, const ToothID& toothId )
{
    if ( auto tooth = getPontic( jawPair, toothId ) )
    {
        sRemoveAndSignal( tooth );

        tooth.reset();
        if ( const auto teethTree = getPonticsTree( jawPair, toothId.jawType() ) )
        {
            if ( teethTree->children().empty() )
                removePonticsTree( jawPair, toothId.jawType() );
        }
    }
}

void removePonticsTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto teethTree = getPonticsTree( jawPair, jawType ) )
    {
        sRemoveAndSignal( teethTree );
    }
}

DentalContainer<std::shared_ptr<Pontic>> getPontics( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    DentalContainer<std::shared_ptr<Pontic>> teeth;
    const std::vector<JawType> jawTypes = jawType == JawType::Unknown
        ? std::vector<JawType>{ JawType::Upper, JawType::Lower }
        : std::vector<JawType>{ jawType };
    for ( const auto type : jawTypes )
    {
        if ( const auto teethTree = getPonticsTree( jawPair, type ) )
        {
            for ( const auto& child : teethTree->children() )
            {
                if ( auto tooth = std::dynamic_pointer_cast<Pontic>( child ) )
                {
                    teeth[tooth->getToothID()] = tooth;
                }
            }
        }
    }
    return teeth;
}

bool hasPontics( const std::shared_ptr<JawPair>& jawPair )
{
    return hasPontics( jawPair, JawType::Upper ) || hasPontics( jawPair, JawType::Lower );
}

bool hasPontics( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType == JawType::Unknown )
        return hasPontics( jawPair );

    if ( const auto teethTree = getPonticsTree( jawPair, jawType ) )
    {
        for ( const auto& child : teethTree->children() )
        {
            if ( const auto tooth = std::dynamic_pointer_cast<Pontic>( child ) )
            {
                return true;
            }
        }
    }
    return false; // no teeth
}

DentalBitset getPonticsIds( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    return getTeethIds( jawPair, jawType, ExactToothType::Pontic );
}

// Pontic
std::shared_ptr<Pontics> getPonticsTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<Pontics>();
    }
    return {}; // not found
}

void addPrintableMatrix(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<PrintableMatrix>& printableMatrix )
{
    auto stage = getStage( jawPair, stageAndJaw );
    if ( !stage )
    {
        stage = makeStage( jawPair, stageAndJaw );
        if ( !stage )
        {
            Logs::error( "Cannot add PrintableMatrix: stage not found or created" );
            return;
        }
    }
    if ( stage )
    {
        if ( auto existingPrintableMatrix = stage->find<PrintableMatrix>() )
        {
            Logs::warn(
                "PrintableMatrix already exists in stage {} for jaw type {}", stageAndJaw.stageIndex,
                toString( stageAndJaw.jawType ) );
            sRemoveAndSignal( existingPrintableMatrix );
        }
        sAddChildAndSignal( *stage, printableMatrix );
    }
    else
    {
        Logs::error( "Cannot add PrintableMatrix: stage not found or created" );
    }
}

void removePrintableMatrix( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    if ( auto stage = getStage( jawPair, stageAndJaw ) )
    {
        if ( auto printableMatrix = stage->find<PrintableMatrix>() )
        {
            sRemoveAndSignal( printableMatrix );
        }
    }
}

std::shared_ptr<PrintableMatrix> getPrintableMatrix(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    if ( auto stage = getStage( jawPair, stageAndJaw ) )
    {
        return stage->find<PrintableMatrix>();
    }
    return nullptr;
}

std::shared_ptr<PrintableMatrix> getPrintableMatrixFromPrintableModel(
    const std::shared_ptr<PrintableModel>& printableModel )
{
    if ( !printableModel || !printableModel->meshPtr() )
        return nullptr;

    auto matrix = std::make_shared<PrintableMatrix>();
    matrix->setMesh( std::make_shared<MR::Mesh>( *printableModel->meshPtr() ) );
    matrix->setXf( printableModel->xf() ); // for export

    matrix->setMeshProtectedPropertyType( printableModel->getMeshProtectedPropertyType() ); // before setRegions()
    matrix->setRegions( printableModel->getRegions() );
    if ( const auto& basis = printableModel->getBasis() )
        matrix->setBasis( *basis );

    matrix->setTrimlinePoints( printableModel->getTrimlinePoints() );
    matrix->setTrimlineType( printableModel->getTrimlineType() );

    matrix->setModelType( printableModel->getModelType() );
    matrix->setHasFillers( printableModel->hasFillers() );
    matrix->setHasLabelOnGingiva( printableModel->hasLabelOnGingiva() );
    matrix->setHasLabelOnTooth( printableModel->hasLabelOnTooth() );
    matrix->setHasFixtureBase( printableModel->hasFixtureBase() );

    return matrix;
}

std::shared_ptr<PrintableModel> makePrintableModel( PrintableModelGeometry geometry, const StageAndJaw& stageAndJaw )
{
    auto printableModel = std::make_shared<PrintableModel>();
    printableModel->setMesh( std::make_shared<MR::Mesh>( std::move( geometry.mesh ) ) );
    printableModel->setName( "Printable model " + toString( stageAndJaw ) );
    // printable model generated in local coordinates !!!
    printableModel->setXf( MR::AffineXf3f{} );
    printableModel->setBasis( geometry.basis );
    printableModel->setMeshProtectedPropertyType( MeshProtectedPropertyType::Region ); // before setRegions()
    printableModel->setRegions( std::move( geometry.regions ) );
    return printableModel;
}

std::shared_ptr<PrintableModel> makeExtendedPrintableModel(
    const PrintableModel& from, PrintableModelExtension extension )
{
    // setMesh, not updateMeshWithNewGeometry: the regions come already carried over to the new mesh
    auto printableModel = std::dynamic_pointer_cast<PrintableModel>( from.shallowClone() );
    printableModel->setMesh( std::make_shared<MR::Mesh>( std::move( extension.mesh ) ) );
    printableModel->setMeshProtectedPropertyType( MeshProtectedPropertyType::Region ); // before setRegions()
    printableModel->setRegions( std::move( extension.regions ) );
    if ( extension.type )
        printableModel->setModelType( *extension.type );
    if ( extension.trimlinePoints )
        printableModel->setTrimlinePoints( *extension.trimlinePoints );
    if ( extension.addsLabelOnGingiva )
        printableModel->setHasLabelOnGingiva( true );
    if ( extension.addsLabelOnTooth )
        printableModel->setHasLabelOnTooth( true );
    if ( extension.addsFixtureBase )
        printableModel->setHasFixtureBase( true );
    if ( extension.addsFillers )
        printableModel->setHasFillers( true );
    return printableModel;
}

void addPrintableModel(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<PrintableModel>& printableModel )
{
    auto stage = getStage( jawPair, stageAndJaw );
    if ( !stage )
    {
        stage = makeStage( jawPair, stageAndJaw );
        if ( !stage )
        {
            Logs::error( "Cannot add PrintableModel: stage not found or created" );
            return;
        }
    }
    if ( stage )
    {
        if ( auto existingPrintableModel = stage->findExactChild<PrintableModel>() )
        {
            Logs::warn(
                "PrintableModel already exists in stage {} for jaw type {}", stageAndJaw.stageIndex,
                toString( stageAndJaw.jawType ) );
            sRemoveAndSignal( existingPrintableModel );
        }
        sAddChildAndSignal( *stage, printableModel );
    }
    else
    {
        Logs::error( "Cannot add PrintableModel: stage not found or created" );
    }
}

void removePrintableModel( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    if ( auto stage = getStage( jawPair, stageAndJaw ) )
    {
        if ( auto printableModel = stage->findExactChild<PrintableModel>() )
        {
            sRemoveAndSignal( printableModel );
        }
    }
}

std::shared_ptr<PrintableModel> getPrintableModel(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    if ( auto stage = getStage( jawPair, stageAndJaw ) )
    {
        return stage->findExactChild<PrintableModel>();
    }
    return nullptr;
}

#ifndef VIEWER_ONLY
namespace
{

// the skull leaves the scene once no jaw pair under root holds it
void sReleaseSkull( MR::Object& root, const std::shared_ptr<SkullVoxels>& skull )
{
    if ( !skull || skull->parent() != &root )
        return;
    const bool held = std::ranges::any_of(
        root.children(),
        [&skull]( const std::shared_ptr<MR::Object>& child )
        {
            const auto pair = child->asType<JawPair>();
            return pair && pair->getSkull() == skull;
        } );
    if ( held )
        return;
    skull->detachFromParent();
    sSignalRemoved( skull );
}

} // namespace

bool addSkull( const std::shared_ptr<JawPair>& jawPair, std::shared_ptr<SkullVoxels> skull )
{
    if ( !jawPair || !skull )
        return false;
    // the skull sits beside the jaw pairs, under whatever holds them: the scene or a console's own root
    const auto root = jawPair->parent();
    if ( !root )
        return false;

    const auto previous = jawPair->getSkull();
    jawPair->setSkull( skull );
    if ( previous != skull )
        sReleaseSkull( *root, previous );

    // a skull shared by several pairs is in the scene once, from the first of them
    if ( skull->parent() == root )
        return true;
    const auto metadata = root->find<CaseMetadata>();
    if ( !( metadata ? root->addChildBefore( skull, metadata ) : root->addChild( skull ) ) )
        return false;

    EventDataObjectAdded eventData{ std::move( skull ) };
    signal()( { Event::Type::ObjectAdded, &eventData } );
    return true;
}

void removeSkull( const std::shared_ptr<JawPair>& jawPair )
{
    if ( !jawPair )
        return;
    const auto skull = jawPair->getSkull();
    jawPair->setSkull( nullptr );
    if ( const auto root = jawPair->parent() )
        sReleaseSkull( *root, skull );
}

void setCaseCBCT( const CBCTSource& source, const std::shared_ptr<SkullVoxels>& skull )
{
    for ( const auto& jawPair : Case::instance().getJawPairs() )
        addSkull( jawPair, skull );
    setCaseCBCTSource( source );
}
#endif

void setCaseCBCTSource( const CBCTSource& source )
{
    for ( const auto& jawPair : Case::instance().getJawPairs() )
    {
        jawPair->setPathToCBCTData( source.folder );
        jawPair->setCBCTDataNameOnServer( source.nameOnServer );
        if ( const auto skull = getCBCT( jawPair ) )
            skull->setSource( source );
    }
}

CBCTSource getCaseCBCTSource()
{
    if ( const auto& activeJawPair = getActiveJawPair(); activeJawPair && !activeJawPair->getCBCTSource().empty() )
        return activeJawPair->getCBCTSource();
    const auto& jawPairs = Case::instance().getJawPairs();
    const auto jawPairWithCBCT = std::ranges::find_if(
        jawPairs, []( const std::shared_ptr<JawPair>& jawPair ) { return !jawPair->getCBCTSource().empty(); } );
    return jawPairWithCBCT != jawPairs.end() ? ( *jawPairWithCBCT )->getCBCTSource() : CBCTSource{};
}

std::shared_ptr<SkullVoxels> getCBCT( [[maybe_unused]] const std::shared_ptr<JawPair>& jawPair )
{
#ifndef VIEWER_ONLY
    if ( jawPair )
    {
        return jawPair->getSkull();
    }
#endif
    return {}; // not found
}

bool addSkullBone( const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<SkullBone> bone )
{
    removeSkullBone( jawPair, jawType );
    assert( bone );
    bone->setName( jawType == JawType::Upper ? "Upper Bone (Maxilla)" : "Lower Bone (Mandible)" );

    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return addJawChild( jaw, bone );
    }
    return false;
}

void removeSkullBone( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto skullBone = getSkullBone( jawPair, jawType ) )
    {
        sRemoveAndSignal( skullBone );
    }
}

std::shared_ptr<SkullBone> getSkullBone( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<SkullBone>();
    }
    return {}; // not found
}

std::shared_ptr<Stage> makeStage( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    auto stages = getStages( jawPair, stageAndJaw.jawType );
    if ( !stages )
    {
        stages = makeStages( jawPair, stageAndJaw.jawType );
        if ( !stages )
            return nullptr;
    }
    if ( auto existingStage = getStage( stages, stageAndJaw.stageIndex ) )
    {
        sRemoveAndSignal( existingStage );
    }
    auto stage = std::make_shared<Stage>();
    stage->setStageIndex( stageAndJaw.stageIndex );
    stage->setName( "Stage " + std::to_string( stageAndJaw.stageIndex ) );
    stage->setVisible( stageAndJaw.stageIndex == DataModel::getActiveStageIndex() );
    stage->setParentLocked( false );
    stages->addChild( stage );
    return stage;
}

std::shared_ptr<Stages> makeStages( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto jaw = getJaw( jawPair, jawType ) )
    {
        if ( auto stages = jaw->find<Stages>() )
        {
            sRemoveAndSignal( stages );
        }
        auto stages = std::make_shared<Stages>();
        stages->setName( "Stages" );
        stages->setParentLocked( false );
        if ( jaw->addChild( stages ) )
            return stages;
    }
    return nullptr;
}

void removeStages( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto jaw = getJaw( jawPair, jawType ) )
    {
        if ( auto stages = jaw->find<Stages>() )
        {
            sRemoveAndSignal( stages );
        }
    }
}

std::shared_ptr<Stage> getStage( const std::shared_ptr<Stages>& stages, const int stageIndex )
{
    for ( const auto& child : stages->children() )
    {
        if ( auto stage = std::dynamic_pointer_cast<Stage>( child ) )
        {
            if ( stage->getStageIndex() == stageIndex )
            {
                return stage;
            }
        }
    }

    return nullptr;
}

std::shared_ptr<Stage> getStage( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    if ( auto stages = getStages( jawPair, stageAndJaw.jawType ) )
        return getStage( stages, stageAndJaw.stageIndex );
    return nullptr;
}

std::shared_ptr<Stages> getStages( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<Stages>();
    }
    return nullptr;
}

std::vector<std::shared_ptr<Stages>> getStages( const std::shared_ptr<JawPair>& jawPair )
{
    std::vector<std::shared_ptr<Stages>> result;
    for ( auto jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( auto stages = getStages( jawPair, jawType ) )
            result.push_back( stages );
    }
    return result;
}

std::shared_ptr<StageGingiva> makeStageGingiva( MR::Mesh mesh, const MR::AffineXf3f& xf, const int stageIndex )
{
    auto stageGingiva = std::make_shared<StageGingiva>();
    stageGingiva->setName( "FakeGingiva" + std::to_string( stageIndex ) );
    stageGingiva->setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    stageGingiva->setXf( xf );
    return stageGingiva;
}

void addStageGingiva(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<StageGingiva>& stageGingiva )
{
    auto stage = getStage( jawPair, stageAndJaw );
    if ( !stage )
    {
        stage = makeStage( jawPair, stageAndJaw );
        if ( !stage )
        {
            Logs::error( "Cannot add StageGingiva: stage not found or created" );
            return;
        }
    }
    if ( auto existingStageGingiva = stage->find<StageGingiva>() )
    {
        Logs::warn(
            "StageGingiva already exists in stage {} for jaw type {}", stageAndJaw.stageIndex,
            toString( stageAndJaw.jawType ) );
        sRemoveAndSignal( existingStageGingiva );
    }
    sAddChildAndSignal( *stage, stageGingiva );
}

void removeStageGingiva( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    if ( auto stage = getStage( jawPair, stageAndJaw ) )
    {
        if ( auto stageGingiva = stage->find<StageGingiva>() )
        {
            sRemoveAndSignal( stageGingiva );
        }
    }
}

std::shared_ptr<StageGingiva> getStageGingiva( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    auto stage = getStage( jawPair, stageAndJaw );
    if ( !stage )
        return nullptr;

    return stage->find<StageGingiva>();
}

bool addTooth( const std::shared_ptr<JawPair>& jawPair, std::shared_ptr<Tooth> tooth )
{
    removeTooth( jawPair, tooth->getToothID() );
    const auto jawType = tooth->getToothID().jawType();
    std::shared_ptr<Teeth> teethTree = getTeethTree( jawPair, jawType );
    if ( !teethTree )
    {
        if ( const auto jaw = getJaw( jawPair, jawType ) )
        {
            teethTree = std::make_shared<Teeth>();
            teethTree->setName( "Teeth" );
            if ( !addJawChild( jaw, teethTree ) )
            {
                teethTree.reset();
            }
        }
    }
    if ( teethTree )
    {
        return sAddChildAndSignal( *teethTree, std::move( tooth ) );
    }

    return false;
}

void removeTooth( const std::shared_ptr<JawPair>& jawPair, const ToothID tid )
{
    if ( auto tooth = getTooth( jawPair, tid ) )
    {
        sRemoveAndSignal( tooth );
        if ( const auto teethTree = getTeethTree( jawPair, tid.jawType() ) )
        {
            if ( teethTree->children().empty() )
                removeTeethTree( jawPair, tid.jawType() );
        }
    }
}

void removeTeethTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto teethTree = getTeethTree( jawPair, jawType ) )
    {
        sRemoveAndSignal( teethTree );
    }
}

std::shared_ptr<Tooth> getTooth( const std::shared_ptr<JawPair>& jawPair, const ToothID tid )
{
    if ( tid.isPontic() )
    {
        if ( const auto ponticsTree = getPonticsTree( jawPair, tid.jawType() ) )
        {
            for ( const auto& child : ponticsTree->children() )
            {
                if ( const auto pontic = std::dynamic_pointer_cast<Pontic>( child ) )
                {
                    if ( pontic->getToothID() == tid )
                        return pontic;
                }
            }
        }
        return {}; // not found
    }
    if ( const auto teethTree = getTeethTree( jawPair, tid.jawType() ) )
    {
        for ( const auto& child : teethTree->children() )
        {
            if ( const auto tooth = std::dynamic_pointer_cast<Tooth>( child ) )
            {
                if ( tooth->getToothID() == tid )
                    return tooth;
            }
        }
    }
    return {}; // not found
}

DentalContainer<std::shared_ptr<Tooth>> getTeeth(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType /* = JawType::Unknown*/,
    const ExactToothType toothType )
{
    const std::vector<JawType> jawTypes = jawType == JawType::Unknown
        ? std::vector<JawType>{ JawType::Upper, JawType::Lower }
        : std::vector<JawType>{ jawType };
    DentalContainer<std::shared_ptr<Tooth>> teeth;
    if ( needTeeth( toothType ) )
    {
        for ( const auto type : jawTypes )
        {
            if ( const auto teethTree = getTeethTree( jawPair, type ) )
            {
                for ( const auto& child : teethTree->children() )
                {
                    if ( auto tooth = std::dynamic_pointer_cast<Tooth>( child ) )
                    {
                        teeth[tooth->getToothID()] = tooth;
                    }
                }
            }
        }
    }
    if ( needPontics( toothType ) )
    {
        for ( const auto type : jawTypes )
        {
            if ( const auto ponticsTree = getPonticsTree( jawPair, type ) )
            {
                for ( const auto& child : ponticsTree->children() )
                {
                    if ( auto pontic = std::dynamic_pointer_cast<Pontic>( child ) )
                    {
                        teeth[pontic->getToothID()] = pontic;
                    }
                }
            }
        }
    }
    return teeth;
}

bool hasTeeth( const std::shared_ptr<JawPair>& jawPair )
{
    return hasTeeth( jawPair, JawType::Upper ) || hasTeeth( jawPair, JawType::Lower );
}

bool hasTeeth( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType == JawType::Unknown )
        return hasTeeth( jawPair );

    if ( const auto teethTree = getTeethTree( jawPair, jawType ) )
    {
        for ( const auto& child : teethTree->children() )
        {
            if ( const auto tooth = std::dynamic_pointer_cast<Tooth>( child ) )
            {
                return true;
            }
        }
    }
    return false; // no teeth
}

DentalBitset getTeethIds(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const ExactToothType toothType )
{
    return getTeeth( jawPair, jawType, toothType ).index();
}

DentalContainer<std::shared_ptr<Tooth>> getQuadrantTeeth(
    const std::shared_ptr<JawPair>& jawPair, const JawQuadrant quadrant, ExactToothType toothType )
{
    DentalContainer<std::shared_ptr<Tooth>> teeth;
    if ( needTeeth( toothType ) )
    {
        for ( const auto type : { JawType::Upper, JawType::Lower } )
        {
            if ( const auto teethTree = getTeethTree( jawPair, type ) )
            {
                for ( const auto& child : teethTree->children() )
                {
                    if ( auto tooth = std::dynamic_pointer_cast<Tooth>( child ) )
                    {
                        if ( tooth->getToothID().quadrant() == quadrant )
                        {
                            teeth[tooth->getToothID()] = tooth;
                        }
                    }
                }
            }
        }
    }
    if ( needPontics( toothType ) )
    {
        for ( const std::shared_ptr<Pontic> tooth : getPontics( jawPair ) )
        {
            if ( tooth->getToothID().quadrant() == quadrant )
            {
                teeth[tooth->getToothID()] = tooth;
            }
        }
    }
    return teeth;
}

std::shared_ptr<Teeth> getTeethTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<Teeth>();
    }
    return {}; // not found
}

bool addVeneer( const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<Veneer> veneer )
{
    removeVeneer( jawPair, jawType );
    assert( veneer );
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return addJawChild( jaw, veneer );
    }
    return false;
}

void removeVeneer( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto veneer = getVeneer( jawPair, jawType ) )
    {
        sRemoveAndSignal( veneer );
    }
}

std::shared_ptr<Veneer> getVeneer( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<Veneer>();
    }
    return {};
}

bool addVeneerMinimumThickness(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType,
    std::shared_ptr<VeneerMinimumThickness> veneerMinimumThickness )
{
    removeVeneerMinimumThickness( jawPair, jawType );
    assert( veneerMinimumThickness );
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return addJawChild( jaw, veneerMinimumThickness );
    }
    return false;
}

void removeVeneerMinimumThickness( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto veneerMinimumThickness = getVeneerMinimumThickness( jawPair, jawType ) )
    {
        sRemoveAndSignal( veneerMinimumThickness );
    }
}

std::shared_ptr<VeneerMinimumThickness> getVeneerMinimumThickness(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<VeneerMinimumThickness>();
    }
    return {};
}

bool addVeneerUnit( const std::shared_ptr<JawPair>& jawPair, std::shared_ptr<Tooth> tooth )
{
    removeVeneerUnit( jawPair, tooth->getToothID() );
    const auto jawType = tooth->getToothID().jawType();
    std::shared_ptr<VeneerUnits> teethTree = getVeneerUnitsTree( jawPair, jawType );
    if ( !teethTree )
    {
        if ( const auto jaw = getJaw( jawPair, jawType ) )
        {
            teethTree = std::make_shared<VeneerUnits>();
            teethTree->setName( "VeneerUnits" );
            if ( !addJawChild( jaw, teethTree ) )
            {
                teethTree.reset();
            }
        }
    }
    if ( teethTree )
    {
        return sAddChildAndSignal( *teethTree, std::move( tooth ) );
    }

    return false;
}

void removeVeneerUnit( const std::shared_ptr<JawPair>& jawPair, const ToothID tid )
{
    if ( auto tooth = getVeneerUnit( jawPair, tid ) )
    {
        tooth->detachFromParent();
        sSignalRemoved( tooth );
        tooth.reset();
        if ( const auto teethTree = getVeneerUnitsTree( jawPair, tid.jawType() ) )
        {
            if ( teethTree->children().empty() )
                removeVeneerUnitsTree( jawPair, tid.jawType() );
        }
    }
}

void removeVeneerUnitsTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( auto teethTree = getVeneerUnitsTree( jawPair, jawType ) )
    {
        sRemoveAndSignal( teethTree );
    }
}

std::shared_ptr<Tooth> getVeneerUnit( const std::shared_ptr<JawPair>& jawPair, const ToothID tid )
{
    if ( const auto teethTree = getVeneerUnitsTree( jawPair, tid.jawType() ) )
    {
        for ( const auto& child : teethTree->children() )
        {
            if ( const auto tooth = std::dynamic_pointer_cast<Tooth>( child ) )
            {
                if ( tooth->getToothID() == tid )
                    return tooth;
            }
        }
    }
    return {}; // not found
}

DentalContainer<std::shared_ptr<Tooth>> getVeneerUnits(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType /* = JawType::Unknown*/ )
{
    DentalContainer<std::shared_ptr<Tooth>> teeth;
    const std::vector<JawType> jawTypes = jawType == JawType::Unknown
        ? std::vector<JawType>{ JawType::Upper, JawType::Lower }
        : std::vector<JawType>{ jawType };
    for ( const auto type : jawTypes )
    {
        if ( const auto teethTree = getVeneerUnitsTree( jawPair, type ) )
        {
            for ( const auto& child : teethTree->children() )
            {
                if ( auto tooth = std::dynamic_pointer_cast<Tooth>( child ) )
                {
                    teeth[tooth->getToothID()] = tooth;
                }
            }
        }
    }
    return teeth;
}

bool hasVeneerUnits( const std::shared_ptr<JawPair>& jawPair )
{
    return hasVeneerUnits( jawPair, JawType::Upper ) || hasVeneerUnits( jawPair, JawType::Lower );
}

bool hasVeneerUnits( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType == JawType::Unknown )
        return hasVeneerUnits( jawPair );

    if ( const auto teethTree = getVeneerUnitsTree( jawPair, jawType ) )
    {
        for ( const auto& child : teethTree->children() )
        {
            if ( const auto tooth = std::dynamic_pointer_cast<Tooth>( child ) )
            {
                return true;
            }
        }
    }
    return false; // no teeth
}

std::shared_ptr<VeneerUnits> getVeneerUnitsTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        return jaw->find<VeneerUnits>();
    }
    return {}; // not found
}

} // namespace DataModel
