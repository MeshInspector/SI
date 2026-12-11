#pragma once
#include "../exports.h"

#include "MarginRings.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRPolyline.h"

#include <string>
#include <vector>

namespace RealGingiva
{

// The crown edge of the gingiva at one moment: where the crown faces meet the rest of it.
struct CrownEdge
{
    std::vector<MR::Vector3f> points;
    MR::Polyline3 line;
};

// A point of a margin ring where the cleanup began, and the tooth it belongs to.
struct RingPoint
{
    MR::Vector3f point;
    ToothID tooth;
};

// How far a step moved the crown edge: from each of its points before the step to the nearest of it after.
struct MarginShift
{
    int edgePointCount = 0; // points of the edge before the step
    int movedPointCount = 0; // of them, farther than the tolerance from the edge after it
    float maxShift = 0.f; // mm, the farthest of them
    float maxSink = 0.f; // mm, the most one went toward the base
    ToothID sunkTooth; // the tooth of the ring nearest to the point that sank most; invalid if none sank
};

// How deep a fill lies under the surface it replaced, on the crown side and on the gingiva side.
struct FillDepth
{
    float crownDepth = 0.f; // mm
    ToothID crownTooth; // the tooth of the ring nearest to the deepest crown point; invalid if none went under
    float gingivaDepth = 0.f; // mm
    ToothID gingivaTooth;
};

// The edge of `crownFaces` against the other valid faces of `mesh`.
[[nodiscard]] DENTALGEOMETRY_API CrownEdge findCrownEdge( const MR::Mesh& mesh, const MR::FaceBitSet& crownFaces );

// The points of `rings` as `points` place them.
[[nodiscard]] DENTALGEOMETRY_API std::vector<RingPoint> collectRingPoints(
    const std::vector<MarginRing>& rings, const MR::VertCoords& points );

// `occlusalDir` points from the base to the bite; `ringPoints` name the tooth of the point that sank most.
[[nodiscard]] DENTALGEOMETRY_API MarginShift measureMarginShift(
    const CrownEdge& before, const CrownEdge& after, const MR::Vector3f& occlusalDir, float tolerance,
    const std::vector<RingPoint>& ringPoints );

// The inner vertices of `fill` in `after`, by their signed distance to `removedFaces` of `before`.
[[nodiscard]] DENTALGEOMETRY_API FillDepth measureFillDepth(
    const MR::Mesh& before, const MR::FaceBitSet& removedFaces, const MR::Mesh& after, const MR::FaceBitSet& fill,
    const MR::FaceBitSet& crownFaces, const std::vector<RingPoint>& ringPoints );

// "moved at 12 of 1340 points, by up to 0.41 mm, sank by up to 0.38 mm at tooth 21" or "did not move".
[[nodiscard]] DENTALGEOMETRY_API std::string describeMarginShift( const MarginShift& shift );

} // namespace RealGingiva
