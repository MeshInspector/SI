#include "Library.h"

#include "DataModelUtils.h"
#include "GlobalCoordinateSystem.h"
#include "Jaw.h"
#include "JawPair.h"
#include "Teeth.h"

#include "Utils/Logs.h"

#include "MRMesh/MRObjectFactory.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSerializer.h"

#include <json/value.h>

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Library )

Library::Library( const Library& other ) : JawPair( other )
{}

std::shared_ptr<MR::Object> Library::clone() const
{
    auto res = std::make_shared<Library>( ProtectedStruct{}, *this );
    return res;
};

void Library::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Library>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void Library::serializeFields_( Json::Value& root ) const
{
    JawPair::serializeFields_( root );
}

void Library::deserializeFieldsDental_( const Json::Value& root )
{
    JawPair::deserializeFieldsDental_( root );
}

} // namespace DataModel
