#include "VeneerMinimumThickness.h"

#include "Jaw.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( VeneerMinimumThickness )

VeneerMinimumThickness::VeneerMinimumThickness()
{
    this->setPickable( false );
}

std::shared_ptr<MR::Object> VeneerMinimumThickness::clone() const
{
    auto res = std::make_shared<VeneerMinimumThickness>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> VeneerMinimumThickness::shallowClone() const
{
    auto res = std::make_shared<VeneerMinimumThickness>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

const JawType VeneerMinimumThickness::getJawType() const
{
    if ( const auto jaw = dynamic_cast<const Jaw*>( parent() ) )
    {
        return jaw->getJawType();
    }
    return JawType::Unknown;
}

void VeneerMinimumThickness::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<VeneerMinimumThickness>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void VeneerMinimumThickness::setMesh( std::shared_ptr<MR::Mesh> )
{
    MLHelpers::fatalError( "Do not use setMesh for VeneerMinimumThickness" );
}

void VeneerMinimumThickness::setMesh( std::shared_ptr<MR::Mesh> mesh, float thickness )
{
    DentalMeshObject::setMesh( mesh );
    thickness_ = thickness;
}
void VeneerMinimumThickness::serializeFields_( Json::Value& root ) const
{
    DentalMeshObject::serializeFields_( root );

    root["Thickness"] = thickness_;
}

void VeneerMinimumThickness::deserializeFieldsDental_( const Json::Value& root )
{
    DentalMeshObject::deserializeFieldsDental_( root );
    if ( !root["Thickness"].isNull() && root["Thickness"].isNumeric() )
        thickness_ = root["Thickness"].asFloat();
}

} // namespace DataModel
