#include "DentalMeshObject.h"

#include "Backup.h"
#include "Case.h"
#include "DataModelUtils.h"
#include "Event.h"

#include "Geometry/GeometryDataUpdater.h"

#include "Utils/JsonReflections.h"
#include "Utils/Logs.h"

#include "MRMesh/MRIRenderObject.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRStringConvert.h"

// #pragma optimize( "", off )

namespace DataModel
{

DentalMeshObject::DentalMeshObject()
{
    setParentLocked( true );

    meshChangedConnection_ = meshChangedSignal.connect( [this]( uint32_t ) { onMeshChanged_(); } );
}

DentalMeshObject::DentalMeshObject( const DentalMeshObject& other ) : MR::ObjectMesh( other )
{
    material_ = other.material_;
    envMap_ = other.envMap_;
    needBackup_ = other.needBackup_;
    sculptingProtectedDentalMesh_ = other.sculptingProtectedDentalMesh_;

    meshChangedConnection_ = meshChangedSignal.connect( [this]( uint32_t ) { onMeshChanged_(); } );

    // set mesh object after clone/shalowClone
    data_.mesh.reset();
}

DentalMeshObject::~DentalMeshObject()
{
    meshChangedConnection_.disconnect();
    LinksMeshesCounter::instance().deleteMesh( data_.mesh, name() );
}

void DentalMeshObject::setXf( const MR::AffineXf3f& xf, MR::ViewportId id )
{
    if ( DataModel::isCaseLocked() )
    {
        Logs::error( "Case is locked, function setXf()" );
        return;
    }

    xfChanging_ = true;
    MR::ObjectMesh::setXf( xf, id );
    xfChanging_ = false;
}

void DentalMeshObject::resetXf( MR::ViewportId id )
{
    if ( DataModel::isCaseLocked() )
    {
        Logs::error( "Case is locked, function resetXf()" );
        return;
    }

    xfChanging_ = true;
    MR::ObjectMesh::resetXf( id );
    xfChanging_ = false;
}

std::shared_ptr<DentalMeshObject::DentalDataWithMesh> DentalMeshObject::beforeGeometryChange()
{
    // dental data may be incorrect while mesh is changing
    setDirtyGeometry( true );

    std::shared_ptr<DentalDataWithMesh> dentalDataWithMesh;
    if ( isNeedCloneDentalDataBeforeGeometryChanged_() )
    {
        dentalDataWithMesh = std::make_shared<DentalDataWithMesh>();
        dentalDataWithMesh->meshBeforeChanges = std::make_shared<MR::Mesh>( *meshPtr() );
        dentalDataWithMesh->dentalData = cloneDentalData();
    }
    return dentalDataWithMesh;
}

void DentalMeshObject::onGeometryChanged( const std::shared_ptr<DentalMeshObject::DentalDataWithMesh>& backup )
{
    if ( backup )
    {
        // we want to protect from corruption dental data while mesh changing and we restore dental data before
        // geometry changed (this code may be removed later after all the problems with unauthorized data modification
        // are resolved.)
        sculptingProtectedDentalMesh_.protectedRegion =
            backup->dentalData->sculptingProtectedDentalMesh.protectedRegion;

        if ( sculptingProtectedDentalMesh_.protectedRegion.any() && backup->meshBeforeChanges &&
             *backup->meshBeforeChanges != *meshPtr() )
        {
            // SP:: Here in the DentalMeshObject we update only faces of the protected region
            // so no need to update it in case only points was changed, like sculpting smooth, add, remove
            if ( backup->modificationType != DentalDataWithMesh::PointsChanged )
            {
                GeometryDataUpdater::GeometryUpdaterData geometryUpdaterData{ *backup->meshBeforeChanges, *meshPtr() };
                if ( backup->modificationType == DentalDataWithMesh::NewMesh )
                {
                    geometryUpdaterData.createdFacesOnNewMesh =
                        std::make_shared<MR::FaceBitSet>( geometryUpdaterData.newMesh.topology.getValidFaces() );
                    geometryUpdaterData.deletedFacesOnOldMesh =
                        std::make_shared<MR::FaceBitSet>( geometryUpdaterData.oldMesh.topology.getValidFaces() );
                }
                MR::FaceBitSet region = sculptingProtectedDentalMesh_.protectedRegion;
                GeometryDataUpdater::update( geometryUpdaterData, region );
                setProtectedRegion( region ); // update and send DentalProtectedAreaChanged event
            }
        }
    }

    // all dental data synchronized with mesh
    setDirtyGeometry( false );

    // send signal
    EventDataDentalGeometryChanged eventData{ this };
    DataModel::signal()( { Event::Type::DentalGeometryChanged, &eventData } );
}

void DentalMeshObject::updateMeshWithPartiallyChangedGeometry( const std::shared_ptr<MR::Mesh>& mesh )
{
    const auto data = beforeGeometryChange();
    setMesh( mesh );
    onGeometryChanged( data );
}

void DentalMeshObject::updateMeshWithNewGeometry( const std::shared_ptr<MR::Mesh>& mesh )
{
    auto data = beforeGeometryChange();
    setMesh( mesh );
    data->modificationType = DentalDataWithMesh::NewMesh;
    onGeometryChanged( data );
}

std::shared_ptr<DentalMeshObject::DentalData> DentalMeshObject::cloneDentalData() const
{
    std::shared_ptr<DentalData> data = std::make_shared<DentalData>();
    data->sculptingProtectedDentalMesh = sculptingProtectedDentalMesh_;
    return data;
}

void DentalMeshObject::swapDentalData( std::shared_ptr<DentalMeshObject::DentalData>& dentalData )
{
    std::swap( sculptingProtectedDentalMesh_, dentalData->sculptingProtectedDentalMesh );
}

void DentalMeshObject::resetDentalData()
{
    sculptingProtectedDentalMesh_.meshProtectedPropertyType = MeshProtectedPropertyType::None;
    sculptingProtectedDentalMesh_.protectedRegion.clear();
}

bool DentalMeshObject::isNeedCloneDentalDataBeforeGeometryChanged_()
{
    if ( sculptingProtectedDentalMesh_.protectedRegion.any() )
        return true;
    return false;
}

void DentalMeshObject::onMeshChanged_()
{
    onMeshChanged();
    needBackup_ = true;
    if ( !geometryDirty_ )
    {
        // send signal
        EventDataDentalGeometryChanged eventData{ this };
        DataModel::signal()( { Event::Type::DentalGeometryChanged, &eventData } );
    }
}

const std::shared_ptr<MR::Mesh>& DentalMeshObject::varMesh()
{
    if ( DataModel::isCaseLocked() )
    {
        MLHelpers::fatalError( "Case is locked, function varMesh()" );
    }
    if ( isMeshFullProtectedForEditing() )
    {
        MLHelpers::fatalError( "Mesh is protected for editing, function varMesh()" );
    }
    if ( LinksMeshesCounter::instance().getCountLinksToMesh( data_.mesh ) > 1 )
    {
        // make copy of mesh if other objects link to this mesh
        setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    }
    return MR::ObjectMesh::varMesh();
}

void DentalMeshObject::setMesh( std::shared_ptr<MR::Mesh> mesh )
{
    if ( !mesh || mesh == data_.mesh )
        return;

    if ( DataModel::isCaseLocked() )
    {
        MLHelpers::fatalError( "Case is locked, function setMesh()" );
    }

    // updating mesh is restricted
    if ( isMeshFullProtectedForEditing() )
    {
        MLHelpers::fatalError( "Mesh is protected for editing, function setMesh()" );
    }
    setMesh_( std::move( mesh ) );
}

void DentalMeshObject::setMesh_( std::shared_ptr<MR::Mesh>&& mesh )
{
    if ( mesh == data_.mesh )
        return;

    if ( data_.mesh )
        LinksMeshesCounter::instance().deleteMesh( data_.mesh, name() );

    MR::ObjectMesh::setMesh( std::move( mesh ) );
    LinksMeshesCounter::instance().addMesh( data_.mesh, name() );
}

std::shared_ptr<MR::Mesh> DentalMeshObject::updateMesh( std::shared_ptr<MR::Mesh> mesh )
{
    if ( DataModel::isCaseLocked() )
    {
        MLHelpers::fatalError( "Case is locked, function updateMesh()" );
    }
    if ( isMeshFullProtectedForEditing() )
    {
        MLHelpers::fatalError( "Mesh is protected for editing, function updateMesh()" );
    }
    if ( mesh != data_.mesh )
    {
        LinksMeshesCounter::instance().deleteMesh( data_.mesh, name() );
        LinksMeshesCounter::instance().addMesh( mesh, name() );
    }
    return MR::ObjectMesh::updateMesh( std::move( mesh ) );
}

void DentalMeshObject::setData( MR::ObjectMeshData&& )
{
    MLHelpers::fatalError( "DentalMeshObject::setData bypasses varMesh(), use setMesh() / updateMesh()" );
}

void DentalMeshObject::updateData( MR::ObjectMeshData& )
{
    MLHelpers::fatalError( "DentalMeshObject::updateData bypasses varMesh(), use setMesh() / updateMesh()" );
}

void DentalMeshObject::cleanMesh()
{
    LinksMeshesCounter::instance().deleteMesh( data_.mesh, name() );
    data_.mesh.reset();
}

bool DentalMeshObject::isMeshNotProtectedForEditing() const
{
    return getMeshProtectedPropertyType() == MeshProtectedPropertyType::None;
}

bool DentalMeshObject::isMeshFullProtectedForEditing() const
{
    return getMeshProtectedPropertyType() == MeshProtectedPropertyType::Full;
}

void DentalMeshObject::setDentalMaterial( const DentalMaterials::DentalMaterial& material )
{
    material_ = material;
    setAmbientStrength( material.ambient );
    setSpecularStrength( material.specular );
    setShininess( material.shininess );
}

DentalMaterials::DentalMaterial DentalMeshObject::getDentalMaterial() const
{
    DentalMaterials::DentalMaterial material;
    material.diffuse = material_.diffuse;
    material.envCoeff = material_.envCoeff;
    material.gamma = material_.gamma;
    material.ambient = getAmbientStrength();
    material.specular = getSpecularStrength();
    material.shininess = getShininess();
    material.useEnvironmentMap = material_.useEnvironmentMap;
    return material;
}

// each setter raises the redraw flag: with a scene texture the viewer re-renders only dirty scenes
void DentalMeshObject::setGlow( const DentalMaterials::GlowParams& glow )
{
    if ( glow_ == glow )
        return;
    glow_ = glow;
    needRedraw_ = true;
}

void DentalMeshObject::resetGlow()
{
    if ( !glow_ )
        return;
    glow_.reset();
    needRedraw_ = true;
}

void DentalMeshObject::keepRuntimeHighlight_( DentalMeshObject& swappedWith )
{
    std::swap( glow_, swappedWith.glow_ );
    needRedraw_ = true;
}

void DentalMeshObject::setupRenderObject_() const
{
    if ( !renderObj_ )
        renderObj_ = createRenderObject<DentalMeshObject>( *this );
    if ( !renderObj_ )
        MR::ObjectMesh::setupRenderObject_();
};

void DentalMeshObject::setProtectedRegion( const MR::FaceBitSet& protectedRegion )
{
    sculptingProtectedDentalMesh_.protectedRegion = protectedRegion;
    // send signal about protected area has been changed
    EventDataDentalProtectedAreaChanged eventData{ this };
    DataModel::signal()( { Event::Type::DentalProtectedAreaChanged, &eventData } );
}

MR::FaceBitSet DentalMeshObject::getProtectedRegion() const
{
    if ( sculptingProtectedDentalMesh_.meshProtectedPropertyType == MeshProtectedPropertyType::Region )
    {
        return sculptingProtectedDentalMesh_.protectedRegion;
    }
    return getSelectedFaces();
}

// Validate Face/Vert BitSets and possibly other data.
// It is Critical to log as Error all values which is need to validate
GeometryDataUpdater::ValidationResult DentalMeshObject::validateDataForSerialize_() const
{
    GeometryDataUpdater::ValidationResult validationResult;

    emplace_back_opt(
        validationResult,
        GeometryDataUpdater::faceBitSetSerializeValidation(
            sculptingProtectedDentalMesh_.protectedRegion, meshPtr()->topology,
            std::string( MLHelpers::typeName( *this ) ) + "::sculptingProtectedDentalMesh_.protectedRegion" ) );

    return validationResult;
}

void DentalMeshObject::serializeFields_( Json::Value& root ) const
{
    if ( meshPtr() )
    {
        // mesh() checks are critically need for SmileInspector, due to FakeGingiva serialization procedure. mesh is
        // removed from FakeGingiva before serialization and checks are not able to be performed.

        const auto& validationResult = validateDataForSerialize_();
        if ( validationResult.size() )
        {
            // It is critical DataModel error. A reason needs to be fixed, specially in case of occur during save
            // (non-load). For load, case will be fixed during resave.
            Logs::error(
                "Datamodel data validation failed for object name:{} type: {} ", name_, MLHelpers::typeName( *this ) );
            assert( false );
        }
    }
    if ( SerializationGuard::serializeMRmetadataEnabled() )
        MR::ObjectMesh::serializeFields_( root );
    root["Name"] = name_;
    root["Type"].append( typeName() );
    root["MeshProtection"] = MLHelpers::JsonReflection::serializeObject( sculptingProtectedDentalMesh_ );
    linkToModel_ = root["Link"].asString();
}

void DentalMeshObject::deserializeFields_( const Json::Value& root )
{
    //    MR::ObjectMesh::deserializeFields_(root);
    deserializeFieldsDental_( root );

    if ( meshPtr() )
    {
        // mesh() checks are critically need for SmileInspector, due to FakeGingiva serialization procedure. mesh is
        // removed from FakeGingiva before serialization and checks are not able to be performed.
        applyValidationFixes( validateDataForSerialize_() );
    }
}

void DentalMeshObject::deserializeFieldsDental_( const Json::Value& root )
{
    name_ = root["Name"].asString();
    if ( !root["MeshProtection"].empty() )
        MLHelpers::JsonReflection::deserializeObject( sculptingProtectedDentalMesh_, root["MeshProtection"] );
    else if ( !root["MeshProtectedPropertyType"].empty() ) // for backward compatibility
    {
        auto meshProtectedPropertyType = MeshProtectedPropertyType::None;
        MLHelpers::JsonReflection::deserializeObject( meshProtectedPropertyType, root["MeshProtectedPropertyType"] );
        setMeshProtectedPropertyType( meshProtectedPropertyType );
    }
}

MR::Expected<std::future<MR::Expected<void>>> DentalMeshObject::serializeModel_(
    const std::filesystem::path& path ) const
{
    // if skipModelSerialization_ is true that model is not changed after the latest backup but it shared state may have
    // chaged shared => non-shared or non-shared => shared and we should serialize model forcible
    if ( skipModelSerialization_ )
    {
        // check if model saved in the latest backup and model in current backup have the same shared state
        const bool isPreviousBackupModelShared = !linkToBackupModel_.empty();
        if ( isPreviousBackupModelShared == modelIsShared_ )
        {
            if ( modelIsShared_ )
            {
                // check if link to shared model saved in the latest backup equals to link to shared model in current
                // backup
                if ( MR::asString( path.generic_u8string() ).ends_with( linkToBackupModel_ ) )
                    return {};
            }
            else
                return {};
        }
    }
    if ( !data_.mesh )
        return {};

    if ( SerializationGuard::shouldSkipModelSerialization( *this ) )
        return {};

    return MR::ObjectMesh::serializeModel_( path );
}

MR::Expected<void> DentalMeshObject::deserializeModel_(
    const std::filesystem::path& path, MR::ProgressCallback progressCb )
{
    if ( DeserializationGuard::shouldSkipModelDeserialization( *this ) )
        return {};

    const auto res = MR::ObjectMesh::deserializeModel_( path, progressCb );
    if ( res )
    {
        data_.vertColors.clear();
        LinksMeshesCounter::instance().addMesh( data_.mesh, typeName() );
    }
    return res;
}

MR::Expected<void> DentalMeshObject::setSharedModel_( const MR::Object& other )
{
    const auto oldMesh = data_.mesh;
    const auto res = ObjectMeshHolder::setSharedModel_( other );
    if ( res )
    {
        if ( oldMesh != data_.mesh )
        {
            LinksMeshesCounter::instance().deleteMesh( oldMesh, name() );
            LinksMeshesCounter::instance().addMesh( data_.mesh, typeName() );
        }
    }
    return res;
}

bool DentalMeshObject::sameModels( const Object& other ) const
{
    if ( const auto dentalMeshObject = dynamic_cast<const DentalMeshObject*>( &other ) )
    {
        return data_.mesh == dentalMeshObject->data_.mesh;
    }
    return false;
}

MR::Expected<void> DentalMeshObject::setSharedModel( const MR::Object& from )
{
    return setSharedModel_( from );
}

} // namespace DataModel
