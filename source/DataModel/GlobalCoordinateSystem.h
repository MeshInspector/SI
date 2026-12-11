#pragma once

#include "exports.h"

#include "MRMesh/MRMeshFwd.h"

namespace DataModel
{

// Returns the O/F directions from the config.
// May different from the output of the JawPair::getGlobalFacialDirection()/JawPair::getGlobalOcclusalDirection()
// functions if the desired O/F directions were changed in the config from the time the case was created to the time it
// was opened. If different, the JP as a whole will have a non-trivial XF
DATAMODEL_API const MR::Vector3f& getGlobalOcclusalDirection();
DATAMODEL_API const MR::Vector3f& getGlobalFacialDirection();

} // namespace DataModel
