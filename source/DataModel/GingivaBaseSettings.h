#pragma once
#include "Utils/Reflection.h"

#include "MRMesh/MRVector3.h"

namespace DataModel
{

// The base a jaw's gingiva stands on, the same for the fake and the real gingiva.
struct GingivaBaseSettings
{
    MR::Vector3f occlusalDirection; // occlusal direction of the whole jaw, before the inclination
    MR::Vector3f facialDirection; // facial direction of the whole jaw
    MR::Vector3f occlusalPlanePoint; // origin of the base's frame
    float bottomInclinationAngle = 0.f; // radians the base is tilted by about the jaw's lateral axis
    float baseOcclusalShift = 0.f; // level of the base along the occlusal direction
    float baseWidth = 0.f; // width of the base
    float baseLingualShift = 0.f; // shift of the base in the lingual direction

    bool operator==( const GingivaBaseSettings& ) const = default;

    MLHELPERS_REFLECTED(
        ( occlusalDirection )( facialDirection )( occlusalPlanePoint )( bottomInclinationAngle )( baseOcclusalShift )(
            baseWidth )( baseLingualShift ) )
};

} // namespace DataModel
