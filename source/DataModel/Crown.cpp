#include "Crown.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Crown )

Crown::Crown()
{}

Crown::Crown( const Crown& other ) : DentalMeshObject( other )
{
    toothID_ = other.toothID_;
}

std::shared_ptr<MR::Object> Crown::clone() const
{
    auto res = std::make_shared<Crown>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> Crown::shallowClone() const
{
    auto res = std::make_shared<Crown>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

void Crown::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Crown>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void Crown::serializeFields_( Json::Value& root ) const
{
    DentalMeshObject::serializeFields_( root );

    root["ToothID"] = MLHelpers::JsonReflection::serializeObject( toothID_ );
}

void Crown::deserializeFieldsDental_( const Json::Value& root )
{
    DentalMeshObject::deserializeFieldsDental_( root );

    MLHelpers::JsonReflection::deserializeObject( toothID_, root["ToothID"] );
}

} // namespace DataModel
