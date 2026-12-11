#pragma once
#include "exports.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRVector3.h"

#include <optional>
#include <vector>

namespace Json
{
class Value;
} // namespace Json

namespace DataModel
{

struct InitialTrimlineParams
{
    float marginOffset = 7.f; // mm the line is kept away from the crown cuts
    size_t controllersAmount = 50; // key points the line is drawn with when keyPointsPerTooth is 0 or there is no arch
    int keyPointsPerTooth = 2; // per tooth on each side of the arch: 1 across its middle, 2 also across its contacts
    float minTurnAngleDeg = 60.f; // key points the line turns sharper than this are dropped
    bool dropSharpTurnsAtCaps = true; // filter the turns again where the line meets a terminal tooth's cap
    float capEndCut = 1.5f; // mm cut off either end of a terminal tooth's cap, and kept clear of the line around it
    bool terminalTooth =
        true; // pull the line to the last tooth of each side and close it behind that tooth by a spline
    float terminalToothOffset = 0.f; // mm the line keeps from the last tooth
    int terminalTransitionTeeth = 1; // teeth over which the offset goes from marginOffset down to terminalToothOffset
    float baseEdgeAngleDeg = 45.f; // a solid scan's base edge: its faces meet at least this far from flat
    float minBaseEdgeLength = 20.f; // mm a run of such edges needs to count as the base edge, not as scan noise

    bool operator==( const InitialTrimlineParams& ) const = default;

    MLHELPERS_REFLECTED( ( marginOffset )( controllersAmount )( keyPointsPerTooth )( minTurnAngleDeg )( dropSharpTurnsAtCaps )( capEndCut )(
        terminalTooth )( terminalToothOffset )( terminalTransitionTeeth )( baseEdgeAngleDeg )( minBaseEdgeLength ) )
};

// The cutting line of the real gingiva as the user left it on the gingiva scan.
struct RealGingivaTrimline
{
    std::vector<MR::Vector3f> keyPoints; // in the scan's own coordinates and loop order: a save renumbers the vertices
    InitialTrimlineParams params; // the line was laid out with these

    bool operator==( const RealGingivaTrimline& ) const = default;
};

// The cutting line settings of technical.Plugins.RealGingiva.initialTrimline.
[[nodiscard]] DATAMODEL_API InitialTrimlineParams loadInitialTrimlineParams();

// The line as a scene object writes it under a key of its own.
[[nodiscard]] DATAMODEL_API Json::Value serializeRealGingivaTrimline( const RealGingivaTrimline& trimline );
// Empty when the json holds no line; the config's params for what it lacks.
[[nodiscard]] DATAMODEL_API std::optional<RealGingivaTrimline> deserializeRealGingivaTrimline(
    const Json::Value& trimlineRoot );

} // namespace DataModel
