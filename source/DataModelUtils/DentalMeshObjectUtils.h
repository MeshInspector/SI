#pragma once
#include "exports.h"

namespace DataModel
{
class DentalMeshObject;
}

namespace DentalMeshObjectUtils
{

DATAMODELUTILS_API void resetTextures( const std::shared_ptr<MR::ObjectMesh>& obj );

} // namespace DentalMeshObjectUtils
