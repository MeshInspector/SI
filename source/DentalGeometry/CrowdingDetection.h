#pragma once

// NB: do NOT include "exports.h" here -- this header is pulled in from GenerateGingiva.h's
// include chain, which is consumed outside DentalGeometry.dll. See the note at the top of
// FakeGingivaAdditionalProcessing.h for what re-entering exports.h from that path breaks.
// Everything below is called only from inside this DLL, so no API macro is needed.

#include "DataModel/CrowdingDetectionSettings.h"

#include "MRMesh/MRVector3.h"

#include <optional>
#include <string_view>
#include <vector>

namespace SI
{

// Angle-based crowding detection, shared by the scalloped-trimline builder and the
// fake-gingiva generator. Both walk the arch tooth by tooth and lay a smooth curve through
// per-tooth anchors; on heavy crowding cases a tooth pushed out of the arch turns its anchor
// into a sharp notch that the curve then has to follow. The test below tells the caller which
// side of which tooth sits in such a notch and should therefore be left out.
// One entry per tooth, in arch order.
struct ToothCrowdingInput
{
    // Empty when the tooth has no usable center, which makes the tooth and both its neighbours
    // unevaluable.
    std::optional<MR::Vector3f> center;
    // Outward (buccal) reference direction. Empty when the caller has none, which degrades the
    // signed test to the unsigned one for this tooth.
    std::optional<MR::Vector3f> outwardDir;
    // Caller-side id shown in the logs: FDI for the trimline, margin index for the gingiva.
    int label = -1;
};

enum class CrowdingStatus
{
    ArchEnd, // first or last tooth: no pair of neighbours to form a triangle with
    MissingNeighbourCenter,
    DegenerateTriangle,
    Evaluated,
};

struct ToothCrowdingResult
{
    bool skipBuccal = false;
    bool skipLingual = false;
    CrowdingStatus status = CrowdingStatus::ArchEnd;
    // Unsigned interior angle of the (prevCenter, currCenter, nextCenter) triangle at curr, in
    // [0, pi] radians. Meaningful only when status is Evaluated.
    float centerTriangleAngle = 0.f;
    // Per-side shares of the full turn around the tooth center, in radians: the sharp side keeps
    // centerTriangleAngle, the reflex side gets 2*pi - centerTriangleAngle.
    float buccalAngle = 0.f;
    float lingualAngle = 0.f;
    // Signed deviation of the tooth center from the prev/next chord along outwardDir, in mm.
    // Positive means displaced buccally. Zero when outwardDir was empty. Measured whatever
    // useSignedAngle says, so the logs can show how far out of the arch a tooth actually sits.
    float deviationAlongOutwardDirMm = 0.f;
    bool hadOutwardDir = false;
    // Distance between the two neighbour centers, in mm. Together with the angle it says how
    // much displacement a given threshold really asks for.
    float neighbourChordLengthMm = 0.f;
};

// Returns one verdict per input tooth, same indexing. Centers are used rather than the
// buccal/lingual anchors themselves so that the test stays available for a tooth whose anchor
// on one side is missing for unrelated reasons.
// logTag prefixes the per-tooth debug lines, so trimline and gingiva runs stay apart in the log.
std::vector<ToothCrowdingResult> detectCrowdedToothSides(
    const std::vector<ToothCrowdingInput>& teethAlongArch, const DataModel::CrowdingDetectionSettings& settings,
    std::string_view logTag );

} // namespace SI
