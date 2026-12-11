#include "GingivaScan.h"

#include "Jaw.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( GingivaScan )

GingivaScan::GingivaScan()
{}

std::shared_ptr<MR::Object> GingivaScan::clone() const
{
    auto res = std::make_shared<GingivaScan>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> GingivaScan::shallowClone() const
{
    auto res = std::make_shared<GingivaScan>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

const JawType GingivaScan::getJawType() const
{
    if ( const auto jaw = dynamic_cast<const Jaw*>( parent() ) )
    {
        return jaw->getJawType();
    }
    return JawType::Unknown;
}

void GingivaScan::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<GingivaScan>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
}

void GingivaScan::applyXfToRealGingivaTrimline( const MR::AffineXf3f& xf )
{
    if ( !realGingivaTrimline_ )
        return;
    for ( MR::Vector3f& keyPoint : realGingivaTrimline_->keyPoints )
        keyPoint = xf( keyPoint );
}

void GingivaScan::serializeFields_( Json::Value& root ) const
{
    DentalMeshObject::serializeFields_( root );
    if ( realGingivaTrimline_ )
        root["RealGingivaTrimline"] = serializeRealGingivaTrimline( *realGingivaTrimline_ );
}

void GingivaScan::deserializeFieldsDental_( const Json::Value& root )
{
    DentalMeshObject::deserializeFieldsDental_( root );
    realGingivaTrimline_ = deserializeRealGingivaTrimline( root["RealGingivaTrimline"] );
    if ( getMeshProtectedPropertyType() == MeshProtectedPropertyType::None )
    {
        // SP:: support and protect old cases
        setMeshProtectedPropertyType( MeshProtectedPropertyType::Topology );
    }
}

} // namespace DataModel
