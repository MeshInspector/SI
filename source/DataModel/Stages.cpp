#include "Stages.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Stages )

Stages::Stages( const Stages& other ) : DentalObject( other )
{}

std::shared_ptr<MR::Object> Stages::clone() const
{
    auto res = std::make_shared<Stages>( ProtectedStruct{}, *this );
    return res;
};

void Stages::swapBase_( MR::Object& other )
{
    if ( other.asType<Stages>() != nullptr )
    {
        std::swap( *static_cast<MR::Object*>( this ), other );
    }
    else
    {
        assert( false );
    }
}

void Stages::deserializeFieldsDental_( const Json::Value& root )
{
    DentalObject::deserializeFieldsDental_( root );
}

void Stages::serializeFields_( Json::Value& root ) const
{
    DentalObject::serializeFields_( root );
    root["Type"].append( Stages::TypeName() );
}

} // namespace DataModel
