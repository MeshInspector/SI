#pragma once
#include "../exports.h"

#include "DataModel/ToothId.h"

#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector3.h"

#include <optional>
#include <vector>

class IArchForm;

namespace RealGingiva
{

// The line modelled round the back of a terminal tooth, standing in for the scan distal of its middle within `reach`.
struct TerminalCap
{
    ToothID tooth;
    MR::Vector3f ringCenter;
    MR::Vector3f distalDir; // along the arch, away from the other teeth
    MR::Vector3f buccalDir; // across the arch, outwards
    float reach = 0.f; // mm from ringCenter
    std::vector<MR::Vector3f> points; // from the buccal side round the back to the lingual one, a scan edge apart
};

// Whether the point is in the part of the scan the cap stands in for.
DENTALGEOMETRY_API bool isBehindTerminalTooth( const TerminalCap& cap, const MR::Vector3f& point );

struct TerminalCapParams
{
    float toothOffset = 0.f; // mm the cap keeps from the tooth
    float reachBeyondRing = 0.f; // mm past the tooth's ring on the scan that the cap stands in for
    float pointSpacing = 0.f; // mm between the cap's points
};

// The cap round the back of a terminal tooth: along its own margin, else along a spline round its ring on the scan.
std::optional<TerminalCap> makeTerminalCap(
    const MR::Mesh& scanMesh, const MR::VertBitSet& ring, const ToothID tooth, const IArchForm& arch,
    const float archCoord, const bool atArchStart, const MR::Contour3f* toothMargin, const TerminalCapParams& params );

// Puts the cap in place of the key points behind the tooth and within endClearance of its ends; false if not one run.
bool spliceTerminalCap(
    std::vector<MR::VertId>& keyVerts, const MR::Mesh& scanMesh, const TerminalCap& cap,
    std::vector<MR::VertId> capVerts, const float endClearance );

} // namespace RealGingiva
