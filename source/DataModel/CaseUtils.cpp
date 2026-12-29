#include "Case.h"

#include "Aligner.h"
#include "Arch.h"
#include "Attachment.h"
#include "Crowns.h"
#include "CTTeeth.h"
#include "DataModelUtils.h"
#include "DentalMeshObject.h"
#include "FakeGingiva.h"
#include "Filler.h"
#include "Fillers.h"
#include "Jaw.h"
#include "Pontic.h"
#include "PrintableModel.h"
#include "RealGingiva.h"
#include "SkullBone.h"
#include "SkullBoneDecimation.h"
#include "Stage.h"
#include "StageGingiva.h"
#include "Stages.h"

#include "Settings/global_config.h"

#include "MRMesh/MRDirectory.h"
#include "MRMesh/MRMeshDecimate.h"
#include "MRMesh/MRObjectFactory.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRSceneSettings.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRMesh/MRZip.h"

#ifndef VIEWER_ONLY
#include "MRVoxels/MRObjectVoxels.h"
#endif

namespace
{

MR::Expected<std::shared_ptr<MR::Object>> sDeserializeObjectTree(
    const std::filesystem::path& folder, const Json::Value& root, const MR::ProgressCallback& progressCb )
{
    std::shared_ptr<MR::Object> resObj;

    // PS: copy from MeshLib
    auto typeTreeSize = root["Type"].size();
    for ( int i = typeTreeSize - 1; i >= 0; --i )
    {
        const auto& type = root["Type"][unsigned( i )];
        if ( type.isString() )
            resObj = MR::createObject( type.asString() );
        if ( resObj )
            break;
    }
    if ( !resObj )
        return MR::unexpected( _t( "Unknown root object type" ) );

    int modelNumber{ 0 };
    int modelCounter{ 0 };
    auto cb = progressCb;
    if ( progressCb )
    {
        std::function<int( const Json::Value& )> calculateModelNum = [&calculateModelNum]( const Json::Value& root )
        {
            int res{ 1 };

            if ( root["Children"].isNull() )
                return res;

            for ( const std::string& childKey : root["Children"].getMemberNames() )
            {
                if ( !root["Children"].isMember( childKey ) )
                    continue;

                const auto& child = root["Children"][childKey];
                if ( child.isNull() )
                    continue;
                res += calculateModelNum( child );
            }

            return res;
        };
        modelNumber = calculateModelNum( root );

        modelNumber = std::max( modelNumber, 1 );
        cb = [progressCb, &modelCounter, modelNumber]( float v )
        {
            return progressCb( ( modelCounter + v ) / modelNumber );
        };
    }

    auto resDeser = resObj->deserializeRecursive( folder, root, cb, &modelCounter );
    if ( !resDeser.has_value() )
    {
        if ( resDeser.error() == MR::stringOperationCanceled() )
            return MR::unexpected( resDeser.error() );
        Logs::error( "Cannot deserialize: {}", resDeser.error() );
        return MR::unexpected( _t( "Cannot deserialize" ) );
    }
    return resObj;
}

MR::Expected<void> sSerializeObjectTree(
    const MR::Object& object, const std::filesystem::path& path, const MR::ProgressCallback& progressCb )
{
    if ( path.empty() )
        return MR::unexpected( _t( "Cannot save to empty path" ) );

    if ( !MR::reportProgress( progressCb, 0.0f ) )
        return MR::unexpectedOperationCanceled();

    Json::Value root;
    root["FormatVersion"] = 1.0;
    root["DataModelVersion"] = DataModel::getCurrentDataModelVersion();

    auto expectedSaveModelFutures = object.serializeRecursive( path, root, 0 );
    if ( !expectedSaveModelFutures.has_value() )
        return MR::unexpected( expectedSaveModelFutures.error() );
    auto& saveModelFutures = expectedSaveModelFutures.value();

    assert( !object.name().empty() );
    auto paramsFile = path / PathUtils::pathToString( object.name() + ".json" );
    if ( !MR::serializeJsonValue( root, paramsFile ) )
    {
        Logs::error( "Cannot write parameters {}", PathUtils::pathToString( paramsFile ) );
        return MR::unexpected( _t( "Cannot write parameters" ) );
    }

#ifndef __EMSCRIPTEN__
    if ( progressCb )
    {
        if ( !MR::reportProgress( progressCb, 0.1f ) )
            return MR::unexpectedOperationCanceled();

        // wait for all models are saved before making compressed folder
        MR::BitSet inProgress( saveModelFutures.size(), true );
        while ( inProgress.any() )
        {
            for ( auto i : inProgress )
            {
                if ( saveModelFutures[i].wait_for( std::chrono::milliseconds( 200 ) ) != std::future_status::timeout )
                    inProgress.reset( i );
            }
            if ( !MR::reportProgress(
                     MR::subprogress( progressCb, 0.1f, 0.9f ), 1.0f - (float)inProgress.count() / inProgress.size() ) )
                return MR::unexpectedOperationCanceled();
        }
    }
#endif

    for ( auto& f : saveModelFutures )
    {
        auto v = f.get();
        if ( !v )
            return v;
    }

    return {};
}

bool sShouldSkipSerializeCloneRevision( const std::shared_ptr<const MR::Object>& o )
{
#ifndef VIEWER_ONLY
    if ( std::dynamic_pointer_cast<const MR::ObjectVoxels>( o ) )
        return true;
#endif
    return o->isAncillary() || std::dynamic_pointer_cast<const DataModel::SerializationPreventer>( o ) ||
        std::dynamic_pointer_cast<const DataModel::Stages>( o ) ||
        std::dynamic_pointer_cast<const DataModel::PrintableModel>( o ) ||
        std::dynamic_pointer_cast<const DataModel::Aligner>( o ) ||
        std::dynamic_pointer_cast<const DataModel::Fillers>( o );
}

DataModel::PreviewGingiva sPreviewGingivaConfig( const DataModel::CaseFileType serializationType )
{
    DataModel::PreviewGingiva previewGingiva = DataModel::PreviewGingiva::AsSet;
    if ( serializationType == DataModel::CaseFileType::PreviewPatient )
        previewGingiva =
            MLHelpers::getConfig<DataModel::PreviewGingiva, "technical.Plugins.Save.PatientViewer.PrioryGingiva">();
    else if ( serializationType == DataModel::CaseFileType::PreviewDoctor )
        previewGingiva =
            MLHelpers::getConfig<DataModel::PreviewGingiva, "technical.Plugins.Save.DoctorViewer.PrioryGingiva">();
    return previewGingiva;
}

std::optional<DataModel::GingivaType> sPreviewPrioryGingiva( const DataModel::CaseFileType serializationType )
{
    std::optional<DataModel::GingivaType> priority;
    switch ( sPreviewGingivaConfig( serializationType ) )
    {
    case DataModel::PreviewGingiva::AsSet:
        break;
    case DataModel::PreviewGingiva::FakeGingiva:
        priority = DataModel::GingivaType::FakeGingiva;
        break;
    case DataModel::PreviewGingiva::RealGingiva:
        priority = DataModel::GingivaType::RealGingiva;
        break;
    }
    return priority;
}

struct PreviewGingivaModels
{
    bool hasFake = false;
    bool hasReal = false;
};

PreviewGingivaModels sPreviewGingivaModels( const MR::Object& jaw, const DataModel::CaseFileType serializationType )
{
    const auto fakeGingiva = jaw.find<DataModel::FakeGingiva>();
    const auto realGingiva = jaw.find<DataModel::RealGingiva>();
    const auto zeroStage = realGingiva ? realGingiva->getZeroStage() : nullptr;
    PreviewGingivaModels models{ .hasFake = bool( fakeGingiva ), .hasReal = zeroStage && zeroStage->meshPtr() };
    // only the plugin of the model the jaw is set to gives it a deformer, and the print OTP bakes the kept one
    if ( serializationType == DataModel::CaseFileType::PreviewDoctor &&
         MLHelpers::getConfig<bool, "technical.Plugins.Save.SaveStageGingivaToOtp">() )
    {
        const PreviewGingivaModels bakeable{
            .hasFake = models.hasFake && fakeGingiva->hasThreadSafeGingivaDeformer(),
            .hasReal = models.hasReal && realGingiva->hasThreadSafeGingivaDeformer() };
        if ( bakeable.hasFake || bakeable.hasReal )
            models = bakeable;
    }
    return models;
}

std::optional<DataModel::GingivaType> sPreviewGingivaType(
    const MR::Object& jaw, const DataModel::CaseFileType serializationType )
{
    const std::optional<DataModel::GingivaType> priority = sPreviewPrioryGingiva( serializationType );
    if ( !priority )
        return std::nullopt;
    const PreviewGingivaModels models = sPreviewGingivaModels( jaw, serializationType );
    std::optional<DataModel::GingivaType> keptType;
    if ( models.hasReal && ( *priority == DataModel::GingivaType::RealGingiva || !models.hasFake ) )
        keptType = DataModel::GingivaType::RealGingiva;
    else if ( models.hasFake )
        keptType = DataModel::GingivaType::FakeGingiva;
    return keptType;
}

bool sShouldSkipSerializePreview(
    const std::shared_ptr<const MR::Object>& o, const DataModel::CaseFileType serializationType,
    const std::unordered_set<std::string>& revisionsUids )
{
    if ( const auto jawPair = std::dynamic_pointer_cast<const DataModel::JawPair>( o ) )
    {
        if ( ( serializationType == DataModel::CaseFileType::PreviewDoctor ||
               serializationType == DataModel::CaseFileType::PreviewPatient ) &&
             !revisionsUids.empty() )
        {
            if ( !revisionsUids.contains( jawPair->getUid() ) )
                return true;
        }
    }

    // keep the per-stage subtree in the print OTP (config-gated, PreviewDoctor only)
    if ( serializationType == DataModel::CaseFileType::PreviewDoctor )
    {
        const bool keepFillers = MLHelpers::getConfig<bool, "technical.Plugins.Save.SaveFillersToOtp">();
        const bool keepStageGingiva = MLHelpers::getConfig<bool, "technical.Plugins.Save.SaveStageGingivaToOtp">();

        if ( ( keepFillers || keepStageGingiva ) &&
             ( std::dynamic_pointer_cast<const DataModel::Stages>( o ) ||
               std::dynamic_pointer_cast<const DataModel::Stage>( o ) ) )
            return false;
        if ( keepFillers &&
             ( std::dynamic_pointer_cast<const DataModel::Fillers>( o ) ||
               std::dynamic_pointer_cast<const DataModel::Filler>( o ) ) )
            return false;
        if ( keepStageGingiva && std::dynamic_pointer_cast<const DataModel::StageGingiva>( o ) )
            return false;
    }

    if ( sShouldSkipSerializeCloneRevision( o ) )
        return true;

    if ( std::dynamic_pointer_cast<const DataModel::DentalObject>( o ) )
    {
        if ( std::dynamic_pointer_cast<const DataModel::Crowns>( o ) ||
             std::dynamic_pointer_cast<const DataModel::CTTeeth>( o ) )
            return true;
        return false;
    }

    if ( std::dynamic_pointer_cast<const DataModel::DentalMeshObject>( o ) )
    {
        // do not export pontics to the patient viewer unless explicitly enabled via config
        if ( serializationType == DataModel::CaseFileType::PreviewPatient &&
             std::dynamic_pointer_cast<const DataModel::Pontic>( o ) &&
             !MLHelpers::getConfig<bool, "technical.Plugins.Save.ExportPonticsToPatientViewer">() )
            return true;

        if ( sPreviewPrioryGingiva( serializationType ) )
        {
            const bool isFake = bool( std::dynamic_pointer_cast<const DataModel::FakeGingiva>( o ) );
            if ( isFake || std::dynamic_pointer_cast<const DataModel::RealGingiva>( o ) )
                return o->parent() &&
                    sPreviewGingivaType( *o->parent(), serializationType ) !=
                    ( isFake ? DataModel::GingivaType::FakeGingiva : DataModel::GingivaType::RealGingiva );
        }

        // serialize only teeth, attachments, skull bone and FakeGingiva without mesh!!!
        if ( std::dynamic_pointer_cast<const DataModel::Attachment>( o ) )
            return serializationType == DataModel::CaseFileType::PreviewDoctor &&
                !MLHelpers::getConfig<bool, "technical.Plugins.Save.SaveAttachmentsToOtp">();
        if ( std::dynamic_pointer_cast<const DataModel::FakeGingiva>( o ) ||
             std::dynamic_pointer_cast<const DataModel::RealGingiva>( o ) ||
             std::dynamic_pointer_cast<const DataModel::ZeroStageGingiva>( o ) ||
             std::dynamic_pointer_cast<const DataModel::Tooth>( o ) )
            return false;

        if ( serializationType == DataModel::CaseFileType::Revision ||
             serializationType == DataModel::CaseFileType::PreviewPatient )
        {
            if ( std::dynamic_pointer_cast<const DataModel::SkullBone>( o ) )
                return true; // skip serialization bones
        }
        else if ( serializationType == DataModel::CaseFileType::PreviewDoctor )
        {
            if ( std::dynamic_pointer_cast<const DataModel::SkullBone>( o ) )
                return false;
        }
        // skip serialization all other DentalMeshObject's
        return true;
    }

    // not dental objects
    if ( std::dynamic_pointer_cast<const DataModel::Arch>( o ) )
    {
        if ( serializationType == DataModel::CaseFileType::PreviewPatient )
            return true; // skip serialize arch
        return false;
    }

    // skip all other objects
    return true;
}

// The per-stage gingiva of the print OTP goes into the snapshot: generated from each live revision,
// attached to its copy, which holds only the revisions the file keeps.
void sBakePrintOtpStageGingivas( MR::Object& snapshot, const DataModel::CaseFileType serializationType )
{
    if ( serializationType != DataModel::CaseFileType::PreviewDoctor )
        return;
    if ( !MLHelpers::getConfig<bool, "technical.Plugins.Save.SaveStageGingivaToOtp">() )
        return;

    // when set, bake the on-screen (real-time) gingiva instead of the full export post-processing
    const bool skipPostprocessing =
        MLHelpers::getConfig<bool, "technical.Plugins.Save.SkipStageGingivaPostprocessing">();

    const auto startTime = std::chrono::steady_clock::now();
    int baked = 0;
    for ( const auto& child : snapshot.children() )
    {
        const auto copy = std::dynamic_pointer_cast<DataModel::JawPair>( child );
        if ( !copy )
            continue;
        if ( const auto& live = DataModel::getJawPairByUid( copy->getUid() ) )
            baked += DataModel::bakeStageGingivas( live, copy, /*isRealTime=*/skipPostprocessing );
    }
    if ( baked > 0 )
        Logs::info(
            "Print OTP: baked per-stage gingiva, {} stage gingivas added in {} ms", baked,
            std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - startTime )
                .count() );
}

std::shared_ptr<MR::Object> sCloneObject( const std::shared_ptr<MR::Object>& obj )
{
    if ( auto dental = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( obj ) )
    {
        return std::dynamic_pointer_cast<DataModel::DentalMeshObject>( dental->shallowClone() );
    }
    return obj->clone();
}

std::shared_ptr<MR::Object> sCloneObjectsRecursive( const std::shared_ptr<MR::Object>& obj )
{
    const auto tree = sCloneObject( obj );
    const auto& children = obj->children();

    for ( int i = 0; i < children.size(); ++i )
    {
        if ( sShouldSkipSerializeCloneRevision( children[i] ) )
            continue;

        tree->addChild( sCloneObjectsRecursive( children[i] ) );
    }
    return tree;
}

bool sIsSerializable(
    const std::shared_ptr<const MR::Object>& object, const DataModel::CaseFileType serializationType,
    const std::unordered_set<std::string>& revisionsUids )
{
    if ( object->isAncillary() )
        return false;
    if ( serializationType == DataModel::CaseFileType::Default &&
         std::dynamic_pointer_cast<const DataModel::SerializationPreventer>( object ) )
        return false;
    if ( ( serializationType == DataModel::CaseFileType::PreviewDoctor ||
           serializationType == DataModel::CaseFileType::PreviewPatient ||
           serializationType == DataModel::CaseFileType::Revision ) &&
         sShouldSkipSerializePreview( object, serializationType, revisionsUids ) )
        return false;
    return true;
}

// The gingiva a Default case stores: a decimated preview, or the export-quality mesh if configured.
MR::Mesh sGingivaMeshToSave( const DataModel::Gingiva& gingiva )
{
    if ( MLHelpers::getConfig<bool, "technical.Plugins.Save.SaveExportQualityGingiva">() )
    {
        // the path Split Export uses: full post-processing, stage 0, no decimation
        auto res = gingiva.generatePerStageMesh( 0 );
        if ( res )
            return std::move( res->mesh );
        Logs::warn(
            "SaveExportQualityGingiva: gingiva regeneration failed ({}); using decimated preview.", res.error() );
    }

    MR::Mesh mesh;
    if ( gingiva.meshPtr() )
        mesh = *gingiva.meshPtr();
    MR::DecimateSettings decimParams;
    decimParams.maxDeletedFaces = static_cast<int>( mesh.topology.getValidFaces().count() ) -
        MLHelpers::getConfig<int, "technical.Plugins.Save.TemporaryMeshFaceCount">();
    MR::decimateMesh( mesh, decimParams );
    return mesh;
}

// Puts the holder's mesh on the copy without the signals setMesh would send.
void sPutMeshOnCopy( DataModel::DentalMeshObject& copy, const MR::ObjectMesh& holder )
{
    copy.setMeshProtectedPropertyType( DataModel::MeshProtectedPropertyType::None );
    (void)copy.setSharedModel( holder );
    // what MR::ObjectMesh::setMesh drops with the old mesh: these index its edges and faces
    copy.selectFaces( {} );
    copy.selectEdges( {} );
    copy.setCreases( {} );
}

void sLightenGingiva( const DataModel::FakeGingiva& live, DataModel::DentalMeshObject& copy )
{
    MR::ObjectMesh holder;
    holder.setMesh( std::make_shared<MR::Mesh>( sGingivaMeshToSave( live ) ) );
    holder.setVertsColorMap( live.getVertsColorMap() );

    copy.setTextures( {} );
    copy.setUVCoords( {} );
    sPutMeshOnCopy( copy, holder );
}

// The decimated copy of a live bone mesh and what it was made from; the live mesh is only read, so the copy
// serves every save until the teeth move out of the box or the settings change.
struct DecimatedBoneEntry
{
    std::weak_ptr<const MR::Mesh> liveMesh;
    MR::Box3f teethBox;
    float teethBoxMargin = 0.f;
    int vertsNearTeeth = 0;
    int vertsElsewhere = 0;
    std::shared_ptr<MR::Mesh> decimatedMesh;
};

bool sMadeFrom(
    const DecimatedBoneEntry& entry, const std::shared_ptr<const MR::Mesh>& liveMesh, const MR::Box3f& teethBox,
    const DataModel::SkullBoneDecimationSettings& settings )
{
    return entry.liveMesh.lock() == liveMesh && entry.teethBox == teethBox &&
        entry.teethBoxMargin == settings.TeethBoxMargin && entry.vertsNearTeeth == settings.VertsNearTeeth &&
        entry.vertsElsewhere == settings.VertsElsewhere;
}

// A heavy bone goes into the file decimated, so saving a case heals it; the live bone stays as it is.
void sLightenSkullBone( const DataModel::SkullBone& live, DataModel::DentalMeshObject& copy )
{
    const auto settings = DataModel::loadSkullBoneDecimationSettings();
    const auto liveMesh = live.sharedMesh();
    if ( !settings.OnSave || !liveMesh || !DataModel::skullBoneNeedsDecimation( *liveMesh, settings ) )
        return;

    const auto jawPair = DataModel::getJawPairFromChild( live.getSharedPtr() );
    const auto teethBox =
        jawPair ? DataModel::teethBoxInBoneMesh( jawPair, live.getJawType(), live.xf().inverse() ) : std::nullopt;
    if ( !teethBox )
    {
        Logs::info( "Bone decimation jaw {}: skipped on save, the jaw has no teeth", int( live.getJawType() ) );
        return;
    }

    // the case and then the preview of one Save, and every Save after: saveToFolder holds mutexSerialization here
    static std::unordered_map<const MR::Mesh*, DecimatedBoneEntry> decimatedBones;
    std::erase_if( decimatedBones, []( const auto& entry ) { return entry.second.liveMesh.expired(); } );
    auto& entry = decimatedBones[liveMesh.get()];
    if ( !sMadeFrom( entry, liveMesh, *teethBox, settings ) )
        entry = {
            .liveMesh = liveMesh,
            .teethBox = *teethBox,
            .teethBoxMargin = settings.TeethBoxMargin,
            .vertsNearTeeth = settings.VertsNearTeeth,
            .vertsElsewhere = settings.VertsElsewhere,
            .decimatedMesh = DataModel::decimateSkullBoneMesh( *liveMesh, live.getJawType(), *teethBox, settings ) };
    if ( !entry.decimatedMesh )
        return;

    MR::ObjectMesh holder;
    holder.setMesh( entry.decimatedMesh );
    sPutMeshOnCopy( copy, holder );
    // the heat map's colours are per vertex of the mesh that is not written
    if ( copy.getColoringType() == MR::ColoringType::VertsColorMap )
        copy.setColoringType( MR::ColoringType::SolidColor );
}

// The tree as the file gets it: new nodes over the same meshes, so the live scene is only read.
std::shared_ptr<MR::Object> sSnapshotTree(
    const MR::Object& object, const DataModel::CaseFileType serializationType,
    const std::unordered_set<std::string>& revisionsUids )
{
    auto copy = object.shallowClone();
    if ( serializationType == DataModel::CaseFileType::Default )
        if ( const auto gingiva = dynamic_cast<const DataModel::FakeGingiva*>( &object ) )
            sLightenGingiva( *gingiva, static_cast<DataModel::DentalMeshObject&>( *copy ) );
    if ( serializationType == DataModel::CaseFileType::Default ||
         serializationType == DataModel::CaseFileType::PreviewDoctor )
        if ( const auto bone = dynamic_cast<const DataModel::SkullBone*>( &object ) )
            sLightenSkullBone( *bone, static_cast<DataModel::DentalMeshObject&>( *copy ) );
    // the viewer finds the gingiva by the jaw's type, so it names the one model the file keeps
    if ( serializationType == DataModel::CaseFileType::PreviewPatient ||
         serializationType == DataModel::CaseFileType::PreviewDoctor )
        if ( const auto jaw = dynamic_cast<const DataModel::Jaw*>( &object ) )
            if ( const auto gingivaType = sPreviewGingivaType( *jaw, serializationType ) )
                static_cast<DataModel::Jaw&>( *copy ).setGingivaType( *gingivaType );
    for ( const auto& child : object.constChildren() )
    {
        if ( sIsSerializable( child, serializationType, revisionsUids ) )
        {
            copy->addChild( sSnapshotTree( *child, serializationType, revisionsUids ) );
            continue;
        }
        // an empty ancillary node keeps the numbering of the siblings, which the keys of the file carry
        auto placeholder = std::make_shared<MR::Object>();
        placeholder->setAncillary( true );
        copy->addChild( std::move( placeholder ) );
    }
    return copy;
}

std::string sComposeCaseFilePrefix( const std::string& caseIdOrName, const bool forCMS )
{
    if ( forCMS )
        return fmt::format( "case_si_{}", caseIdOrName );
    return caseIdOrName;
}

std::string sComposeCaseFileName(
    const std::string& caseIdOrName, const DataModel::CaseFileType caseFileType, const std::string& revisionUid,
    const bool forCMS )
{
    const auto prefix = sComposeCaseFilePrefix( caseIdOrName, forCMS );
    std::string timePostfix;
    if ( caseFileType == DataModel::CaseFileType::Revision ||
         caseFileType == DataModel::CaseFileType::RevisionsSummary )
    {
        auto now = std::chrono::system_clock::now();
        timePostfix = fmt::format( "{:%Y_%m_%d_%H_%M_%S}", std::chrono::floor<std::chrono::seconds>( now ) );
    }

    switch ( caseFileType )
    {
    case DataModel::CaseFileType::PreviewDoctor:
        return fmt::format( "{}_preview", prefix );
    case DataModel::CaseFileType::PreviewPatient:
        return fmt::format( "{}_preview_{}", prefix, revisionUid );
    case DataModel::CaseFileType::Revision:
        return fmt::format( "{}_revision_{}_{}", prefix, timePostfix, revisionUid );
    case DataModel::CaseFileType::RevisionsSummary:
        return fmt::format( "{}_revisions_summary_{}", prefix, timePostfix );
    default:
        return prefix;
    };
    return prefix;
}

// Empty when there is no such key, or its value is not a string
std::string sStringOf( const Json::Value& object, const char* const key )
{
    const auto& value = object[key];
    return value.isString() ? value.asString() : std::string{};
}

std::mutex mutexSerialization;
std::mutex mutexDeserialization;

} // namespace

namespace DataModel
{

MR::Expected<CaseTree> loadFromFile(
    const std::filesystem::path& filePath, const CaseFileType caseFileType, const MR::ProgressCallback& progressCb )
{
    MR::UniqueTemporaryFolder folder;
    if ( !folder )
        return MR::unexpected( _t( "Cannot create temporary folder" ) );

    const auto res = MR::decompressZip( filePath, folder );
    if ( !res.has_value() )
        return MR::unexpected( res.error() );

    return loadFromFolder( folder, caseFileType, progressCb );
}

MR::Expected<CaseTree> loadFromFolder(
    const std::filesystem::path& folder, const CaseFileType caseFileType, const MR::ProgressCallback& progressCb )
{
    std::error_code ec;
    std::filesystem::path jsonFile;
    for ( auto entry : MR::Directory{ folder, ec } )
    {
        // unlike extension() this works even if full file name is simply ".json"
        if ( entry.path().u8string().ends_with( u8".json" ) )
        {
            jsonFile = entry.path();
            break;
        }
    }
    auto readRes = MR::deserializeJsonValue( jsonFile );
    if ( !readRes.has_value() )
    {
        return MR::unexpected( readRes.error() );
    }

    const auto& root = readRes.value();

    int version = -1;
    if ( root.isMember( "DataModelVersion" ) )
    {
        if ( !root["DataModelVersion"].isInt() )
            return MR::unexpected( _t( "Invalid case file format." ) );
        version = root["DataModelVersion"].asInt();
    }
    else
        version = 3; // we save Data Model version starting from version 3

    if ( getCurrentDataModelVersion() < version )
        return MR::unexpected( _t(
            "This case was saved in a newer version of application and cannot be opened in your current version.\nPlease update the application and try again." ) );

    std::lock_guard<std::mutex> lock( mutexDeserialization );

    DeserializationGuard guard( caseFileType, version );
    const auto parseResult = sDeserializeObjectTree( folder, root, progressCb );
    if ( !parseResult.has_value() )
        return MR::unexpected( parseResult.error() );

    // the guard resets its version on destruction, so the caller gets the file's version here
    return CaseTree{ .root = parseResult.value(), .dataModelVersion = version };
}

std::optional<CaseInfo> readCaseInfo( const std::filesystem::path& path )
{
    if ( PathUtils::hasExtension( path, PathUtils::FileExtension::Zip ) )
    {
        const MR::UniqueTemporaryFolder folder;
        if ( !folder )
        {
            Logs::error( "Cannot create temporary folder" );
            return {};
        }
        if ( const auto unpacked = MR::decompressZip( path, folder ); !unpacked )
        {
            Logs::warn( "Cannot unpack {}: {}", PathUtils::pathToString( path ), unpacked.error() );
            return {};
        }
        return readCaseInfo( folder / "Root.json" );
    }

    const auto root = MR::deserializeJsonValue( path );
    if ( !root || !root->isObject() )
        return {};
    const auto& version = ( *root )["DataModelVersion"];
    CaseInfo info{ .dataModelVersion = version.isInt() ? version.asInt() : -1 };
    const auto& children = ( *root )["Children"];
    if ( info.dataModelVersion > getCurrentDataModelVersion() || !children.isObject() )
        return info;
    // the metadata is one of the children of the root, told by the last name in its type
    for ( const auto& child : children )
    {
        if ( !child.isObject() )
            continue;
        const auto& type = child["Type"];
        if ( !type.isArray() || type.empty() || !type[type.size() - 1].isString() ||
             type[type.size() - 1].asString() != CaseMetadata::TypeName() )
            continue;

        // not by deserialization of CaseMetadata: it throws on unexpected value, and copy of autosave may hold one
        info.savedAt = sStringOf( child, CaseMetadata::cBackupTimeKey );
        CaseMetadata& metadata = info.metadata.emplace();
        metadata.caseName = sStringOf( child, "caseName" );
        if ( metadata.caseName.empty() )
            metadata.caseName = sStringOf( child, "caseId" ); // name of this key in old cases
        metadata.cloudCMSId = sStringOf( child, "cloudCMSId" );
        metadata.externalId = sStringOf( child, "externalId" );
        metadata.doctorFirstName = sStringOf( child, "doctorFirstName" );
        metadata.doctorLastName = sStringOf( child, "doctorLastName" );
        metadata.patientFirstName = sStringOf( child, "patientFirstName" );
        metadata.patientLastName = sStringOf( child, "patientLastName" );
        metadata.comment = sStringOf( child, "comment" );
        return info;
    }
    return info;
}

MR::Expected<void> saveToFile(
    const MR::Object& root, const std::filesystem::path& filePath, const CaseFileType caseFileType,
    const std::unordered_set<std::string>& revisionsUids, const MR::ProgressCallback& progressCb )
{
    // a notification disappears, and the reason a case was not saved is needed afterwards
    const auto fail = [&filePath]( const std::string& error )
    {
        if ( error != MR::stringOperationCanceled() )
            Logs::error( "Cannot save {}: {}", PathUtils::pathToString( filePath ), error );
        return MR::unexpected( error );
    };

    MR::UniqueTemporaryFolder tempFolder;
    if ( !tempFolder )
        return fail( _t( "Cannot create temporary folder" ) );

    const auto resSave =
        saveToFolder( root, tempFolder, caseFileType, revisionsUids, MR::subprogress( progressCb, 0.f, .9f ) );
    if ( !resSave )
        return fail( resSave.error() );

    const auto resZip = MR::compressZip( filePath, tempFolder, { .cb = MR::subprogress( progressCb, 0.9f, 1.0f ) } );
    if ( !resZip )
        return fail( resZip.error() );
    return {};
}

MR::Expected<void> saveToFolder(
    const MR::Object& root, const std::filesystem::path& folder, const CaseFileType caseFileType,
    const std::unordered_set<std::string>& revisionsUids, const MR::ProgressCallback& progressCb )
{
    std::lock_guard<std::mutex> lock( mutexSerialization );

    SerializationGuard guard( caseFileType );

    // Autosave keeps its own tree and reads back what serialization writes into it, so it is saved as is
    const bool fromSnapshot = caseFileType != CaseFileType::Autosave && caseFileType != CaseFileType::Full;
    if ( !fromSnapshot )
    {
        const auto resSave = sSerializeObjectTree( root, folder, progressCb );
        if ( !resSave )
            return MR::unexpected( resSave.error() );
        return {};
    }

    const auto snapshot = sSnapshotTree( root, caseFileType, revisionsUids );
    sBakePrintOtpStageGingivas( *snapshot, caseFileType );
    const auto resSave = sSerializeObjectTree( *snapshot, folder, progressCb );
    if ( !resSave )
        return MR::unexpected( resSave.error() );
    return {};
}

CaseFileType SerializationGuard::sSerializationType = CaseFileType::Default;

SerializationGuard::SerializationGuard( const CaseFileType serializationType )
{
    MR::SceneSettings::set(
        MR::SceneSettings::StringType::MeshSerializeFormat,
        MLHelpers::getConfig<std::string, "technical.Plugins.Save.SerializeMeshFormat">() );

    sSerializationType = serializationType;
}

SerializationGuard::~SerializationGuard()
{
    sSerializationType = CaseFileType::Default;
}

CaseFileType SerializationGuard::getSerializationType()
{
    return sSerializationType;
}

bool SerializationGuard::shouldSkipModelSerialization( const MR::Object& obj )
{
    if ( getSerializationType() == CaseFileType::Revision )
    {
        // In Revision mode, only attachments meshes are serialized.
        return dynamic_cast<const Attachment*>( &obj ) == nullptr;
    }
    // the real gingiva is deformed anew from its zero stage, which is saved
    if ( dynamic_cast<const RealGingiva*>( &obj ) )
        return true;
    if ( getSerializationType() == CaseFileType::Autosave || getSerializationType() == CaseFileType::PreviewDoctor ||
         getSerializationType() == CaseFileType::Revision )
    {
        // skip serialization of FakeGingiva mesh
        if ( dynamic_cast<const FakeGingiva*>( &obj ) )
            return true;
    }
    return false;
}

bool SerializationGuard::serializeMRmetadataEnabled()
{
    return MLHelpers::getConfig<bool, "technical.Plugins.Save.SerializeMeshLibMetadata">();
}

CaseFileType DeserializationGuard::sDeserializationCaseFileType = CaseFileType::Default;
int DeserializationGuard::sDeserializationDataModelVersion = ApplicationDataModelVersion;

DeserializationGuard::DeserializationGuard( const CaseFileType caseFileType, const int version )
{
    sDeserializationCaseFileType = caseFileType;
    sDeserializationDataModelVersion = version;
}

DeserializationGuard::~DeserializationGuard()
{
    sDeserializationCaseFileType = CaseFileType::Default;
    sDeserializationDataModelVersion = getCurrentDataModelVersion();
}

CaseFileType DeserializationGuard::getDeserializationType()
{
    return sDeserializationCaseFileType;
}

int DeserializationGuard::getDataModelVersion()
{
    return sDeserializationDataModelVersion;
}

bool DeserializationGuard::shouldSkipModelDeserialization( const MR::Object& obj )
{
    if ( getDeserializationType() == CaseFileType::Revision )
    {
        // In Revision mode, only attachments meshes are deserialized.
        return dynamic_cast<const Attachment*>( &obj ) == nullptr;
    }
    // skip deserialization of FakeGingiva and RealGingiva meshes for all modes
    {
        if ( dynamic_cast<const FakeGingiva*>( &obj ) || dynamic_cast<const RealGingiva*>( &obj ) )
            return true;
    }
    // StageGingiva mesh is not consumed anywhere yet; if that changes, be careful with existing case types
    if ( dynamic_cast<const StageGingiva*>( &obj ) )
        return true;
    return false;
}
//////////////////////////////

std::filesystem::path getCaseFileExtension( const CaseFileType caseFileType )
{
    switch ( caseFileType )
    {
    case CaseFileType::PreviewDoctor:
    case CaseFileType::PreviewPatient:
        return u8".otps";
    case CaseFileType::Revision:
        return u8".sir";
    case CaseFileType::RevisionsSummary:
        return u8".json";
    default:
        return u8".zip";
    };
    return u8".zip";
}

std::string composeCaseFileName(
    const std::filesystem::path& caseFileName, const CaseFileType caseFileType, const std::string& revisionUid )
{
    return sComposeCaseFileName( PathUtils::pathToString( caseFileName.stem() ), caseFileType, revisionUid, false );
}

std::filesystem::path composeCaseFileNameWithExtension(
    const std::filesystem::path& caseFileName, const CaseFileType caseFileType, const std::string& revisionUid )
{
    // appended, not replaced: name may have dot of its own
    return PathUtils::stringToPath( composeCaseFileName( caseFileName, caseFileType, revisionUid ) ) +=
        getCaseFileExtension( caseFileType );
}

std::string composeCaseFileNameForCMS(
    const std::string& cloudId, const CaseFileType caseFileType, const std::string& revisionUid )
{
    return sComposeCaseFileName( cloudId, caseFileType, revisionUid, true );
}

std::filesystem::path composeCaseFileNameForCMSWithExtension(
    const std::string& cloudId, const CaseFileType caseFileType, const std::string& revisionUid )
{
    return PathUtils::stringToPath( composeCaseFileNameForCMS( cloudId, caseFileType, revisionUid ) )
        .replace_extension( getCaseFileExtension( caseFileType ) );
}

std::string composeCaseFileCbctNameForCMS( const std::string& cloudId, const std::filesystem::path& cbstDataName )
{
    return composeCaseFileNameForCMS( cloudId, CaseFileType::Default ) + "_cbct_" +
        PathUtils::pathToString( cbstDataName );
}

std::filesystem::path composeCaseFileCbctNameForCMSWithExtension(
    const std::string& cloudId, const std::filesystem::path& cbstDataName )
{
    return PathUtils::stringToPath( composeCaseFileCbctNameForCMS( cloudId, cbstDataName ) )
        .replace_extension( getCaseFileExtension( CaseFileType::Default ) );
}

std::string setupNameForFilename( const JawPair& jawPair )
{
    std::string name = jawPair.getRevisionName();
    if ( name.empty() )
        name = jawPair.getUid();
    name = PathUtils::sanitizeFilename( name );
    std::ranges::replace( name, ' ', '_' );
    return name;
}

std::shared_ptr<JawPair> cloneJawPair( const std::shared_ptr<JawPair>& jawPairParent )
{
    const auto cloned = sCloneObjectsRecursive( jawPairParent );
    return std::dynamic_pointer_cast<JawPair>( cloned );
}

} // namespace DataModel
