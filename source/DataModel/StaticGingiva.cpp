
#include "StaticGingiva.h"

#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( StaticGingiva )
StaticGingiva::StaticGingiva( const StaticGingiva& other ) : Gingiva( other )
{}

StaticGingiva::StaticGingiva() : Gingiva()
{}

std::shared_ptr<MR::Object> StaticGingiva::clone() const
{
    auto res = std::make_shared<StaticGingiva>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> StaticGingiva::shallowClone() const
{
    auto res = std::make_shared<StaticGingiva>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

void StaticGingiva::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<StaticGingiva>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

} // namespace DataModel
