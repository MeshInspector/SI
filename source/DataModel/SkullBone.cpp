#include "SkullBone.h"

#include "Jaw.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( SkullBone )

SkullBone::SkullBone( const SkullBone& other ) : DentalMeshObject( other )
{}

std::shared_ptr<MR::Object> SkullBone::clone() const
{
    auto res = std::make_shared<SkullBone>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> SkullBone::shallowClone() const
{
    auto res = std::make_shared<SkullBone>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

const JawType SkullBone::getJawType() const
{
    if ( const auto jaw = dynamic_cast<const Jaw*>( parent() ) )
    {
        return jaw->getJawType();
    }
    return JawType::Unknown;
}

void SkullBone::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<SkullBone>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
}

} // namespace DataModel
