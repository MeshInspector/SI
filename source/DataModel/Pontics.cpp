#include "Pontics.h"

#include "Jaw.h"

#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Pontics )

Pontics::Pontics( const Pontics& other ) : DentalObject( other )
{}

std::shared_ptr<MR::Object> Pontics::clone() const
{
    auto res = std::make_shared<Pontics>( ProtectedStruct{}, *this );
    return res;
};

JawType Pontics::getJawType() const
{
    if ( const auto jaw = dynamic_cast<const Jaw*>( parent() ) )
    {
        return jaw->getJawType();
    }
    return JawType::Unknown;
}

void Pontics::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Pontics>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

} // namespace DataModel
