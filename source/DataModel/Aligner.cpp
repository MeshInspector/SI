#include "Aligner.h"

#include "Geometry/GeometryDataUpdater.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Aligner );

Aligner::Aligner()
{
    setLocked( true );
}

Aligner::Aligner( const Aligner& other ) : DentalMeshObject( other )
{
    setLocked( true );
}

std::shared_ptr<MR::Object> Aligner::clone() const
{
    auto res = std::make_shared<Aligner>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> Aligner::shallowClone() const
{
    auto res = std::make_shared<Aligner>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

void Aligner::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Aligner>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
}

void Aligner::deserializeFieldsDental_( const Json::Value& root )
{
    DentalMeshObject::deserializeFieldsDental_( root );
    if ( !root["xf"].empty() )
    {
        MR::AffineXf3f xf;
        MLHelpers::JsonReflection::deserializeObject( xf, root["xf"] );
        setXf( xf );
    }
}

void Aligner::serializeFields_( Json::Value& root ) const
{
    DentalMeshObject::serializeFields_( root );
    root["Type"].append( Aligner::TypeName() );
    root["xf"] = MLHelpers::JsonReflection::serializeObject( xf() );
}

GeometryDataUpdater::ValidationResult Aligner::validateDataForSerialize_() const
{
    auto validationResult = DentalMeshObject::validateDataForSerialize_();

    emplace_back_opt(
        validationResult,
        GeometryDataUpdater::faceBitSetSerializeValidation(
            regions_.inner, meshPtr()->topology, std::string( MLHelpers::typeName( *this ) ) + "::regions_.inner" ) );

    return validationResult;
}

void Aligner::setRegions( const AlignerRegions& regions )
{
    regions_ = regions;

    updateProtectedRegion_();
}

void Aligner::updateProtectedRegion_()
{
    if ( getMeshProtectedPropertyType() != MeshProtectedPropertyType::Region )
        return;

    MR::FaceBitSet protectedRegion = regions_.inner & meshPtr()->topology.getValidFaces(); // validation
    if ( getProtectedRegion() != protectedRegion )
    {
        DentalMeshObject::setProtectedRegion( protectedRegion );
        Logs::debug( "Update aligner protected region." );
    }
}

} // namespace DataModel
