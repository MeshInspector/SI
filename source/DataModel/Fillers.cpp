#include "Fillers.h"

#include "Jaw.h"

#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Fillers )

Fillers::Fillers( const Fillers& other ) : DentalObject( other )
{}

std::shared_ptr<MR::Object> Fillers::clone() const
{
    auto res = std::make_shared<Fillers>( ProtectedStruct{}, *this );
    return res;
};

const JawType Fillers::getJawType() const
{
    if ( const auto jaw = dynamic_cast<const Jaw*>( parent() ) )
    {
        return jaw->getJawType();
    }
    return JawType::Unknown;
}

void Fillers::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Fillers>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

} // namespace DataModel
