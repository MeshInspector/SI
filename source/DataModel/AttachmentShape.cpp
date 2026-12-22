#include "AttachmentShape.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( AttachmentShape )

AttachmentShape::AttachmentShape( const AttachmentShape& other ) : DentalMeshObject( other )
{
    shapeName_ = other.shapeName_;
    allowedRange_ = other.allowedRange_;
    checkExceptions_ = other.checkExceptions_;
}

std::shared_ptr<MR::Object> AttachmentShape::clone() const
{
    auto res = std::make_shared<AttachmentShape>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> AttachmentShape::shallowClone() const
{
    auto res = std::make_shared<AttachmentShape>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

void AttachmentShape::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<AttachmentShape>() )
    {
        std::swap<AttachmentShape>( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

} // namespace DataModel
