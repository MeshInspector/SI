#pragma once
#include "../exports.h"

#include "DataModel/RealGingivaMarkup.h"

#include "MRMesh/MRMeshFwd.h"

#include <map>
#include <string>

namespace RealGingiva
{

constexpr float cDegenerateAspectRatio = 1000.f; // a face thinner than 1 to this is degenerate
constexpr float cFoldedEdgeAngleDeg = 120.f; // an edge whose faces turn further apart than this is folded
constexpr float cFoldedEdgeAngleCos = -0.5f; // the cosine of cFoldedEdgeAngleDeg

// What is wrong with a zero stage's topology, counted by the regions of its markup, a seam by the two it parts.
struct ZeroStageTopology
{
    int holeCount = 0; // the zero stage is closed by its wall and bottom
    size_t componentCount = 0;
    size_t degenerateFaceCount = 0; // thinner than cDegenerateAspectRatio
    size_t selfIntersectingFaceCount = 0;
    std::map<std::string, size_t> crossingPairsByRegions;
    std::map<std::string, size_t> spikeTipsByRegion; // their angles adding up to less than the spike params say
    std::map<std::string, size_t> foldedEdgesByRegion; // their faces turned further apart than cFoldedEdgeAngleDeg

    [[nodiscard]] DENTALGEOMETRY_API bool hasProblems() const;
};

[[nodiscard]] DENTALGEOMETRY_API ZeroStageTopology
inspectZeroStageTopology( const MR::Mesh& mesh, const DataModel::RealGingivaMarkup& markup, float minSpikeSumAngleDeg );

[[nodiscard]] DENTALGEOMETRY_API std::string describeZeroStageTopology( const ZeroStageTopology& topology );

// Inspects the zero stage and logs what it found: a warning if anything is wrong, an info line if nothing is.
DENTALGEOMETRY_API void logZeroStageTopology(
    const MR::Mesh& mesh, const DataModel::RealGingivaMarkup& markup, float minSpikeSumAngleDeg );

} // namespace RealGingiva
