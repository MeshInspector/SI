#include "ZeroStageGingiva.h"

#include "Case.h"

#include "Geometry/GeometryDataUpdater.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

namespace
{

// Before version 9 the markup kept its crown and the edges round the bottom, and the sockets under a key of their own.
RealGingivaMarkup sDeserializeMarkupBeforeVersion9( const Json::Value& root )
{
    Json::Value markupJson = root["Markup"];
    if ( markupJson.isMember( "exportRegions" ) )
    {
        markupJson["exportRegions"].removeMember( "crown" );
        markupJson["exportRegions"].removeMember( "bottomBoundary" );
    }
    if ( !markupJson.isMember( "toothSockets" ) )
        markupJson["toothSockets"] = root.isMember( "ToothSockets" )
            ? root["ToothSockets"]
            : MLHelpers::JsonReflection::serializeObject( DentalContainer<MR::FaceBitSet>{} );
    RealGingivaMarkup markup;
    MLHelpers::JsonReflection::deserializeObject( markup, markupJson );
    return markup;
}

// What the markup does not save, found anew from what it does.
void sRestoreUnsavedMarkup( RealGingivaMarkup& markup, const MR::MeshTopology& topology )
{
    markup.exportRegions.crown = MR::FaceBitSet( topology.faceSize() );
    for ( const auto& patch : markup.underTooth )
        markup.exportRegions.crown |= *patch;
    markup.exportRegions.restoreBottomBoundary( topology );
}

} // namespace

MR_ADD_CLASS_FACTORY( ZeroStageGingiva )

ZeroStageGingiva::ZeroStageGingiva()
{
    setName( "Zero Stage Gingiva" );
    setLocked( true );
    setVisible( false );
    setMeshProtectedPropertyType( MeshProtectedPropertyType::Full );
}

std::shared_ptr<MR::Object> ZeroStageGingiva::clone() const
{
    auto res = std::make_shared<ZeroStageGingiva>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
}

std::shared_ptr<MR::Object> ZeroStageGingiva::shallowClone() const
{
    auto res = std::make_shared<ZeroStageGingiva>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

void ZeroStageGingiva::setGeometry( RealGingivaGeometry geometry )
{
    setMeshProtectedPropertyType( MeshProtectedPropertyType::None );
    setMesh( std::make_shared<MR::Mesh>( std::move( geometry.zeroStageMesh ) ) );
    setMeshProtectedPropertyType( MeshProtectedPropertyType::Full );
    markup_ = std::move( geometry.markup );
    basis_ = geometry.basis;
    toothXfs_ = std::move( geometry.zeroStageToothXfs );
    wallSeeds_ = std::move( geometry.wallSeeds );
    params_ = std::move( geometry.params );
    trimline_ = std::move( geometry.trimline );
    automaticBaseShift_ = geometry.automaticBaseShift;
    baseRing_ = std::move( geometry.baseRing );
}

RealGingivaGeometry ZeroStageGingiva::getGeometry() const
{
    RealGingivaGeometry geometry;
    if ( meshPtr() )
        geometry.zeroStageMesh = *meshPtr();
    geometry.markup = markup_;
    geometry.basis = basis_;
    geometry.zeroStageToothXfs = toothXfs_;
    geometry.wallSeeds = wallSeeds_;
    geometry.params = params_;
    geometry.trimline = trimline_;
    geometry.automaticBaseShift = automaticBaseShift_;
    geometry.baseRing = baseRing_;
    return geometry;
}

void ZeroStageGingiva::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<ZeroStageGingiva>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
}

void ZeroStageGingiva::serializeFields_( Json::Value& root ) const
{
    DentalMeshObject::serializeFields_( root );
    root["Markup"] = MLHelpers::JsonReflection::serializeObject( markup_ );
    root["Basis"] = MLHelpers::JsonReflection::serializeObject( basis_ );
    root["ToothXfs"] = MLHelpers::JsonReflection::serializeObject( toothXfs_ );
    root["WallSeeds"] = MLHelpers::JsonReflection::serializeObject( wallSeeds_ );
    root["Params"] = MLHelpers::JsonReflection::serializeObject( params_ );
    if ( trimline_ )
        root["Trimline"] = serializeRealGingivaTrimline( *trimline_ );
    if ( automaticBaseShift_ )
        root["AutomaticBaseShift"] = *automaticBaseShift_;
    if ( baseRing_ )
        root["BaseRing"] = MLHelpers::JsonReflection::serializeObject( *baseRing_ );
}

void ZeroStageGingiva::deserializeFieldsDental_( const Json::Value& root )
{
    DentalMeshObject::deserializeFieldsDental_( root );
    if ( root.isMember( "Markup" ) )
    {
        if ( DeserializationGuard::getDataModelVersion() >= StrictReflectionDataModelVersion )
            MLHelpers::JsonReflection::deserializeObject( markup_, root["Markup"] );
        else
            markup_ = sDeserializeMarkupBeforeVersion9( root );
        if ( meshPtr() )
            sRestoreUnsavedMarkup( markup_, meshPtr()->topology );
    }
    if ( root.isMember( "Basis" ) )
        MLHelpers::JsonReflection::deserializeObject( basis_, root["Basis"] );
    if ( root.isMember( "ToothXfs" ) )
        toothXfs_ = MLHelpers::JsonReflection::deserializeObject<DentalContainer<MR::AffineXf3f>>( root["ToothXfs"] );
    if ( root.isMember( "WallSeeds" ) )
        MLHelpers::JsonReflection::deserializeObject( wallSeeds_, root["WallSeeds"] );
    // the config's for what the case lacks, so the params gain or lose a field without a new case version
    params_ = loadZeroStageParams();
    if ( root.isMember( "Params" ) )
        MLHelpers::JsonReflection::deserializeObject<
            MLHelpers::JsonReflection::Flags::allowMissingItems | MLHelpers::JsonReflection::Flags::allowUnusedItems>(
            params_, root["Params"] );
    // a zero stage saved before its rings could be smoothed was built with them as the scan has them
    if ( !root.isMember( "Params" ) || !root["Params"].isMember( "marginCorrection" ) )
        params_.marginCorrection.enabled = false;
    trimline_ = deserializeRealGingivaTrimline( root["Trimline"] );
    automaticBaseShift_.reset();
    if ( root.isMember( "AutomaticBaseShift" ) )
        automaticBaseShift_ = root["AutomaticBaseShift"].asFloat();
    baseRing_.reset();
    if ( root.isMember( "BaseRing" ) )
    {
        // lenient, as the key is written by hand to need no case version; a layout of another build is checked instead
        BaseRingLayout baseRing;
        MLHelpers::JsonReflection::deserializeObject<
            MLHelpers::JsonReflection::Flags::allowMissingItems | MLHelpers::JsonReflection::Flags::allowUnusedItems>(
            baseRing, root["BaseRing"] );
        if ( baseRing.isConsistent() )
            baseRing_ = std::move( baseRing );
        else
            Logs::warn(
                "Real gingiva: the base ring layout of the zero stage is inconsistent, so its stages carry the "
                "base by the teeth" );
    }
}

GeometryDataUpdater::ValidationResult ZeroStageGingiva::validateDataForSerialize_() const
{
    auto validationResult = DentalMeshObject::validateDataForSerialize_();
    if ( !meshPtr() )
        return validationResult;

    const std::string typeName{ MLHelpers::typeName( *this ) };
    const auto validate = [&]( const MR::FaceBitSet& faces, const std::string& name )
    {
        emplace_back_opt(
            validationResult,
            GeometryDataUpdater::faceBitSetSerializeValidation( faces, meshPtr()->topology, typeName + "::" + name ) );
    };
    validate( markup_.exportRegions.interproximal, "exportRegions.interproximal" );
    validate( markup_.exportRegions.wall, "exportRegions.wall" );
    validate( markup_.exportRegions.bottom, "exportRegions.bottom" );
    validate( markup_.deformable, "deformable" );
    for ( const auto& underTooth : markup_.underTooth )
        validate( *underTooth, "underTooth::" + std::to_string( underTooth.id().fdi() ) );
    for ( const auto& toothSocket : markup_.toothSockets )
        validate( *toothSocket, "toothSockets::" + std::to_string( toothSocket.id().fdi() ) );
    emplace_back_opt(
        validationResult,
        GeometryDataUpdater::vertBitSetSerializeValidation(
            wallSeeds_, meshPtr()->topology, typeName + "::wallSeeds" ) );

    return validationResult;
}

} // namespace DataModel
