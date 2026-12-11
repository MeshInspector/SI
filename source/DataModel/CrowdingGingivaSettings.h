#pragma once

#include "Utils/Reflection.h"

namespace DataModel
{

// What the fake gingiva does with a tooth side the crowding detection flagged. Paired with
// CrowdingDetectionSettings, which says how the flag is measured.
struct CrowdingGingivaSettings
{
    bool skipWallSlices = true; // master switch: treat a flagged tooth side as absent when shaping the wall
    bool useHardSliceBridge = false; // bridge from the first layer below the margin instead of ramping in
    float sliceBridgeRampEndT = 0.35f; // wall height fraction over which the ramped bridge reaches full weight
    bool keepBottomMonotonic = false; // keep the base kink-free across a bridged span
    int neighbourSlicesToSkip = 1; // extra margin slices to drop off each neighbour of a flagged tooth

    MLHELPERS_REFLECTED(
        ("SkipWallSlices", skipWallSlices)
        ("UseHardSliceBridge", useHardSliceBridge)
        ("SliceBridgeRampEndT", sliceBridgeRampEndT)
        ("KeepBottomMonotonic", keepBottomMonotonic)
        ("NeighbourSlicesToSkip", neighbourSlicesToSkip))
};

} // namespace DataModel
