#include "GlobalCoordinateSystem.h"

#include "Settings/global_config.h"

#include "MRMesh/MRVector3.h"

namespace DataModel
{

const MR::Vector3f& getGlobalOcclusalDirection()
{
    return MLHelpers::getConfig<MR::Vector3f, "technical.GlobalOcclusalDirection">();
}

const MR::Vector3f& getGlobalFacialDirection()
{
    return MLHelpers::getConfig<MR::Vector3f, "technical.GlobalFacialDirection">();
}

} // namespace DataModel
