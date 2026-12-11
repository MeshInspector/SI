#include "OriginalScan.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( OriginalScan )

OriginalScan::OriginalScan()
{
    setLocked( true );
    setMeshProtectedPropertyType( MeshProtectedPropertyType::Full );
}

OriginalScan::OriginalScan( const OriginalScan& other ) : DentalMeshObject( other )
{
    type_ = other.type_;
}

std::shared_ptr<MR::Object> OriginalScan::clone() const
{
    return shallowClone(); // do not copy mesh
};

std::shared_ptr<MR::Object> OriginalScan::shallowClone() const
{
    auto res = std::make_shared<OriginalScan>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

void OriginalScan::resetDentalData()
{
    DentalMeshObject::resetDentalData();
    setMeshProtectedPropertyType( MeshProtectedPropertyType::Full );
}

void OriginalScan::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<OriginalScan>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void OriginalScan::serializeFields_( Json::Value& root ) const
{
    DentalMeshObject::serializeFields_( root );

    root["JawType"] = MLHelpers::JsonReflection::serializeObject( type_ );
    // a key of its own: the XF of MeshLib is written only under a config key and is never read back
    root["ScanXf"] = MLHelpers::JsonReflection::serializeObject( xf() );
}

void OriginalScan::deserializeFieldsDental_( const Json::Value& root )
{
    DentalMeshObject::deserializeFieldsDental_( root );

    MLHelpers::JsonReflection::deserializeObject( type_, root["JawType"] );

    if ( root.isMember( "ScanXf" ) )
    {
        MR::AffineXf3f scanXf;
        MLHelpers::JsonReflection::deserializeObject( scanXf, root["ScanXf"] );
        // past the setXf of DentalMeshObject, which refuses on a locked case: a locked case is read too
        MR::ObjectMesh::setXf( scanXf );
    }

    setVisible( false );
}

} // namespace DataModel
