#include "DentalMeshObjectUtils.h"

namespace DentalMeshObjectUtils
{

void resetTextures( const std::shared_ptr<MR::ObjectMesh>& obj )
{
    if ( obj )
    {
        obj->setVisualizeProperty( false, MR::MeshVisualizePropertyType::Texture, MR::ViewportMask::all() );
        obj->setTextures( {} );
        obj->setUVCoords( {} );
    }
}

} // namespace DentalMeshObjectUtils
