#include "Teeth.h"

#include "Jaw.h"

#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Teeth )

Teeth::Teeth( const Teeth& other ) : DentalObject( other )
{}

std::shared_ptr<MR::Object> Teeth::clone() const
{
    auto res = std::make_shared<Teeth>( ProtectedStruct{}, *this );
    return res;
};

const JawType Teeth::getJawType() const
{
    if ( const auto jaw = dynamic_cast<const Jaw*>( parent() ) )
    {
        return jaw->getJawType();
    }
    return JawType::Unknown;
}

void Teeth::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Teeth>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

} // namespace DataModel
