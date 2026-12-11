#pragma once

#include "ToothId.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRVector2.h"
#include "MRMesh/MRVector3.h"

#include <vector>

namespace DataModel
{

// How a zero stage laid out the base ring its wall stands on, so that a stage lays it out again around its own teeth.
struct BaseRingLayout
{
    std::vector<ToothID> teethAlongArch;
    std::vector<MR::Vector3f>
        zeroStageToothCenters; // of each tooth's margin where the zero stage put it, in arch order
    std::vector<MR::Vector3f> ringTopPoints; // the trimline's grid, which the base ring takes its spacing from
    MR::Vector3f occlusalDir;
    MR::Vector3f occlusalPlanePoint;
    float occlusalShift = 0.f; // mm the base lies along occlusalDir from occlusalPlanePoint
    float width = 0.f; // mm the base ring keeps off the line of the tooth centres
    float lingualShift = 0.f; // mm, the jaw's own and, unless tapered, the automatic one
    float terminalTaperedShift = 0.f; // mm added to lingualShift, fading out at the first and the last tooth
    MR::Vector2i marginGridResolution;
    int teethGapGridXResolution = 0;
    std::vector<MR::Vector3f> zeroStageRing; // the ring as laid out on the zero stage, one point per slice

    // Whether its fields agree with one another, as a layout read leniently from a case may not.
    bool isConsistent() const
    {
        return !teethAlongArch.empty() && zeroStageToothCenters.size() == teethAlongArch.size() &&
            zeroStageRing.size() >= 3 && zeroStageRing.size() == ringTopPoints.size() && width > 0.f;
    }

    MLHELPERS_REFLECTED( ( teethAlongArch )( zeroStageToothCenters )( ringTopPoints )( occlusalDir )( occlusalPlanePoint )(
        occlusalShift )( width )( lingualShift )( terminalTaperedShift )( marginGridResolution )(
        teethGapGridXResolution )( zeroStageRing ) )
};

} // namespace DataModel
