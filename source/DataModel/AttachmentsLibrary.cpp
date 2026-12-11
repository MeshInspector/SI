#include "AttachmentsLibrary.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRCylinder.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"
#include "MRMesh/MRUniteManyMeshes.h"

namespace DataModel
{
static const char LIBRARY_NAME[] = "LibraryName";

MR_ADD_CLASS_FACTORY( AttachmentsLibrary )

AttachmentsLibrary::AttachmentsLibrary( const AttachmentsLibrary& other ) : DentalObject( other )
{
    libraryName_ = other.libraryName_;
}

std::shared_ptr<MR::Object> AttachmentsLibrary::clone() const
{
    auto res = std::make_shared<AttachmentsLibrary>( ProtectedStruct{}, *this );
    return res;
};

std::shared_ptr<MR::Object> AttachmentsLibrary::shallowClone() const
{
    auto res = std::make_shared<AttachmentsLibrary>( ProtectedStruct{}, *this );
    return res;
}

void AttachmentsLibrary::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<AttachmentsLibrary>() )
    {
        std::swap<AttachmentsLibrary>( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void AttachmentsLibrary::serializeFields_( Json::Value& root ) const
{
    DentalObject::serializeFields_( root );

    root[LIBRARY_NAME] = MLHelpers::JsonReflection::serializeObject( libraryName_ );
}

void AttachmentsLibrary::deserializeFieldsDental_( const Json::Value& root )
{
    DentalObject::deserializeFieldsDental_( root );

    MLHelpers::JsonReflection::deserializeObject( libraryName_, root[LIBRARY_NAME] );
}

std::vector<std::shared_ptr<AttachmentShape>> AttachmentsLibrary::getShapes()
{
    std::vector<std::shared_ptr<AttachmentShape>> result;
    for ( const auto& child : children() )
    {
        if ( auto shape = std::dynamic_pointer_cast<AttachmentShape>( child ) )
        {
            result.emplace_back( shape );
        }
    }
    return result;
}

void AttachmentsLibrary::addShape( std::shared_ptr<AttachmentShape> shape )
{
    addChild( std::move( shape ) );
}

} // namespace DataModel
