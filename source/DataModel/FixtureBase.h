#pragma once

#include "exports.h"

#include "JawType.h"

#include "Utils/JsonReflections.h"
#include "Utils/MergeType.h"

#include "MRMesh/MRColor.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRVector2.h"
#include "MRMesh/MRVector3.h"

#include <cfloat>
#include <climits>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// The base plate a printable model may be merged with: what its archive holds and how the export applies
// it. Here rather than beside the algorithm, since what reads the archive and what merges it are peers
namespace DataModel::FixtureBase
{

enum class EngravingPosition
{
    Top,
    Bottom,

    Default = Top
};

struct EngravingData
{
    MergeType mergeType = MergeType::Default;
    std::vector<std::string> lines;

    EngravingPosition position = EngravingPosition::Top;

    // rectangle border corners on XY plane
    MR::Vector2f topLeft;
    MR::Vector2f bottomRight;

    // in mms
    float depth = 1.f;
    std::optional<float> height; // might be calculated depending on the box defined

    bool operator==( const EngravingData& other ) const = default;
};

struct OperationData
{
    MergeType mergeType = MergeType::Default;
    std::filesystem::path file; // either a whole absolute path or just a filename from the archive
    MR::Mesh mesh;

    bool operator==( const OperationData& other ) const = default;
};

struct AppConfigParams
{
    float distanceBetweenLines = FLT_MAX;
    std::filesystem::path fontPath; // file name, see Utils::Platform::findFontFile
    std::filesystem::path fontFile; // fontPath resolved by caller, not serialized
    float engravingEps = FLT_MAX;
    std::set<std::string> validPlaceholders; // just to have in config
    bool doRemesh = false;
    int subdivideMaxEdgeSplits = INT_MAX;
    float subdivideMaxEdgeLen = FLT_MAX;
    float decimateMaxEdgeLen = FLT_MAX;
    MR::Color additiveObjColor;
    MR::Color subtractiveObjColor;
    float subtractiveFixtureBaseShiftEps = FLT_MAX;
    float additiveFixtureBaseShiftEps = FLT_MAX;

    bool operator==( const AppConfigParams& other ) const = default;

    MLHELPERS_REFLECTED(("DistanceBetweenLines", distanceBetweenLines)
        ("FontPath", fontPath)
        ("EngravingEps", engravingEps)
        ("ValidPlaceholders", validPlaceholders)
        ("DoRemesh", doRemesh)
        ("SubdivideMaxEdgeSplits", subdivideMaxEdgeSplits)
        ("SubdivideMaxEdgeLen", subdivideMaxEdgeLen)
        ("DecimateMaxEdgeLen", decimateMaxEdgeLen)
        ("AdditiveObjColor", additiveObjColor)
        ("SubtractiveObjColor", subtractiveObjColor)
        ("SubtractiveFixtureBaseShiftEps", subtractiveFixtureBaseShiftEps)
        ("AdditiveFixtureBaseShiftEps", additiveFixtureBaseShiftEps))
};

// in the basis of the printable model: XY is its bottom plane, Z its occlusal direction
struct PlacementOffset
{
    float shiftX = 0.f; // mm
    float shiftY = 0.f; // mm
    float rotationAngleDegrees = 0.f; // around Z, through the basis origin

    bool operator==( const PlacementOffset& other ) const = default;

    MLHELPERS_REFLECTED(("ShiftX", shiftX)("ShiftY", shiftY)("RotationAngleDegrees", rotationAngleDegrees))
};

struct Settings
{
    std::string filename; // of a JSON file

    // meshes' orientation
    MR::Vector3f occlusal;
    MR::Vector3f facial;
    MR::Vector3f origin;

    std::vector<OperationData> operations;
    std::vector<EngravingData> engravings;

    std::map<JawType, PlacementOffset> placementOffsets; // set in the export dialog, the same for every stage

    bool operator==( const Settings& other ) const = default;
};

} // namespace DataModel::FixtureBase
