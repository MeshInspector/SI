#include "StageGingiva.h"

#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( StageGingiva )

StageGingiva::StageGingiva( const StageGingiva& other ) : Gingiva( other )
{}

StageGingiva::StageGingiva() : Gingiva()
{}

std::shared_ptr<MR::Object> StageGingiva::clone() const
{
    auto res = std::make_shared<StageGingiva>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> StageGingiva::shallowClone() const
{
    auto res = std::make_shared<StageGingiva>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

void StageGingiva::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<StageGingiva>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

} // namespace DataModel
