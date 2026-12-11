#include "VeneerUnits.h"

#include "Jaw.h"

#include "MRMesh/MRObjectFactory.h"

#include <json/value.h>

namespace DataModel
{
MR_ADD_CLASS_FACTORY( VeneerUnits )

VeneerUnits::VeneerUnits( const VeneerUnits& ) = default;

std::shared_ptr<MR::Object> VeneerUnits::clone() const
{
    auto res = std::make_shared<VeneerUnits>( ProtectedStruct{}, *this );
    return res;
};

const JawType VeneerUnits::getJawType() const
{
    if ( const auto jaw = dynamic_cast<const Jaw*>( parent() ) )
    {
        return jaw->getJawType();
    }
    return JawType::Unknown;
}

std::string VeneerUnits::getLibraryName() const
{
    return libraryName_;
}

void VeneerUnits::setLibraryName( const std::string& libraryName )
{
    libraryName_ = libraryName;
}

void VeneerUnits::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<VeneerUnits>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
}

void VeneerUnits::serializeFields_( Json::Value& root ) const
{
    DentalObject::serializeFields_( root );
    root["LibraryName"] = libraryName_;
}

void VeneerUnits::deserializeFieldsDental_( const Json::Value& root )
{
    DentalObject::deserializeFieldsDental_( root );
    if ( !root["LibraryName"].isNull() && root["LibraryName"].isString() )
    {
        libraryName_ = root["LibraryName"].asString();
    }
};

} // namespace DataModel
