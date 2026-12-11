#include "Crowns.h"

#include "Jaw.h"

#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Crowns )

Crowns::Crowns( const Crowns& other ) : DentalObject( other )
{}

std::shared_ptr<MR::Object> Crowns::clone() const
{
    auto res = std::make_shared<Crowns>( ProtectedStruct{}, *this );
    return res;
};

const JawType Crowns::getJawType() const
{
    if ( const auto jaw = dynamic_cast<const Jaw*>( parent() ) )
    {
        return jaw->getJawType();
    }
    return JawType::Unknown;
}

void Crowns::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Crowns>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

} // namespace DataModel
