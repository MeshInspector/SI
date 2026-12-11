#include "CTTeeth.h"

#include "Jaw.h"

#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( CTTeeth )

CTTeeth::CTTeeth( const CTTeeth& other ) : DentalObject( other )
{}

std::shared_ptr<MR::Object> CTTeeth::clone() const
{
    auto res = std::make_shared<CTTeeth>( ProtectedStruct{}, *this );
    return res;
};

const JawType CTTeeth::getJawType() const
{
    if ( const auto jaw = dynamic_cast<const Jaw*>( parent() ) )
    {
        return jaw->getJawType();
    }
    return JawType::Unknown;
}

void CTTeeth::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<CTTeeth>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

} // namespace DataModel
