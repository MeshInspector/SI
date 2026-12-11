#pragma once

#include "Utils/Reflection.h"

#include "MRMesh/MRConstants.h"

namespace DataModel
{

// What the scalloped trimline does with a tooth side the crowding detection flagged. Paired
// with CrowdingDetectionSettings, which says how the flag is measured.
struct CrowdingTrimlineSettings
{
    bool skipProtrudingTeeth = true; // master switch for the trimline side of the feature
    bool preserveIpAcrossSkippedTooth = false; // still emit the interproximal anchors next to a skipped tooth
    bool anchorNeighbourIpByAngle = true; // instead put them on the margin at an angle off the middle
    float neighbourAnchorAngle = 60.f * MR::PI_F / 180.f; // that angle, at the tooth center toward the gap

    // Needed for the same reason as in CrowdingDetectionSettings: ExportSettings compares
    // ScallopedTrimlineParams, whose defaulted == needs one on every member.
    bool operator==( const CrowdingTrimlineSettings& other ) const = default;

    MLHELPERS_REFLECTED(
        ("SkipProtrudingTeeth", skipProtrudingTeeth)
        ("PreserveIpAcrossSkippedTooth", preserveIpAcrossSkippedTooth)
        ("AnchorNeighbourIpByAngle", anchorNeighbourIpByAngle)
        ("NeighbourAnchorAngle", neighbourAnchorAngle))
};

} // namespace DataModel
