#include "Nightguard.h"

#include "Jaw.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Nightguard )

Nightguard::Nightguard()
{}

std::shared_ptr<MR::Object> Nightguard::clone() const
{
    auto res = std::make_shared<Nightguard>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> Nightguard::shallowClone() const
{
    auto res = std::make_shared<Nightguard>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

JawType Nightguard::getJawType() const
{
    if ( const auto jaw = dynamic_cast<const Jaw*>( parent() ) )
    {
        return jaw->getJawType();
    }
    return JawType::Unknown;
}

void Nightguard::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Nightguard>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

} // namespace DataModel
