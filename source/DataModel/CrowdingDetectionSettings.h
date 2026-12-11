#pragma once

#include "Utils/Reflection.h"

#include "MRMesh/MRConstants.h"

namespace DataModel
{

// How crowding is measured. Shared verbatim by the scalloped trimline and the fake gingiva:
// both walk the arch tooth by tooth and lay a smooth curve through per-tooth anchors, and both
// are dragged into a notch by a tooth pushed out of the arch. Carries no switch of its own --
// each consumer decides for itself whether to act on the verdict.
struct CrowdingDetectionSettings
{
    // A tooth side is flagged when its share of the center-triangle angle is at or below this.
    // Three neighbouring teeth are nearly collinear, so the useful range starts around 120 deg.
    float protrusionAngle = 135.f * MR::PI_F / 180.f;
    // Split the angle into a sharp side and a reflex one by the sign of the tooth's deviation
    // from the neighbours' chord, so only the notched side is flagged rather than both.
    bool useSignedAngle = true;

    // Needed: ScallopedTrimlineParams has a defaulted operator==, which ExportDataSupplier
    // compares through ExportSettings, and a defaulted == needs one on every member.
    bool operator==( const CrowdingDetectionSettings& other ) const = default;

    MLHELPERS_REFLECTED(("ProtrusionAngle", protrusionAngle)("UseSignedAngle", useSignedAngle))
};

} // namespace DataModel
