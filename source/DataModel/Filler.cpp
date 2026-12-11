#include "Filler.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Filler )

Filler::Filler()
{
    setLocked( true );
}

Filler::Filler( const Filler& other ) : DentalMeshObject( other )
{
    setLocked( true );
}

std::shared_ptr<MR::Object> Filler::clone() const
{
    auto res = std::make_shared<Filler>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> Filler::shallowClone() const
{
    auto res = std::make_shared<Filler>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

void Filler::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Filler>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
}

void Filler::deserializeFieldsDental_( const Json::Value& root )
{
    DentalMeshObject::deserializeFieldsDental_( root );
    setVisible( false ); // fillers should be shown only in export plugin
}

void Filler::serializeFields_( Json::Value& root ) const
{
    DentalMeshObject::serializeFields_( root );
    root["Type"].append( Filler::TypeName() );
}

} // namespace DataModel
