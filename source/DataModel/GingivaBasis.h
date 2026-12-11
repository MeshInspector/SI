#pragma once
#include "Utils/Reflection.h"

#include "MRMesh/MRVector3.h"

namespace DataModel
{

struct GingivaBasis
{
    // base params
    MR::Vector3f occlusalDir; // occlusal direction of a whole jaw
    MR::Vector3f facialDir; // facial direction of a whole jaw
    MR::Vector3f basePoint; // basis origin of a whole jaw, placed on cutting plane
    MLHELPERS_REFLECTED( ( occlusalDir ) ( facialDir ) ( basePoint ) )
};

} // namespace DataModel
