#pragma once
#include "../exports.h"

#include "CrownPatches.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRExpected.h"
#include "MRMesh/MRFaceFace.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector3.h"

namespace RealGingiva
{

using DataModel::CutFillParams;

struct CollarCleanupParams
{
    bool refillLongEdges = false;
    // an edge longer than this many times both its zero-stage length and `edgeLength` is cut out
    float longEdgeFactor = 0.f;
    // what an edge of `crownFaces` goes by instead of `edgeLength`, and a cut mostly theirs is filled at, if longer
    float crownEdgeLength = 0.f;
    // an edge whose two faces turn further apart than this, where they did not on the zero stage, is cut out; 0 - off
    float spikeAngleDeg = 0.f;
    // hops the cut-out faces are widened by
    int expandHops = 0;
    // a strip of the zone narrower than twice this many hops left between a cut and the zone's edge or a cut goes too
    int stripHops = 0;
    // a thin strip beside a cut and touching these goes however long it is, not kept as a narrow stretch of the zone
    const MR::FaceBitSet* stripsAlwaysCutAt = nullptr;
    // the zone's mean edge, which a long edge is measured against; the fill goes by `fill.edgeLength`
    float edgeLength = 0.f;
    int relaxIterations = 0;
    CutFillParams fill;
    // the crown patches: kept marked as the fill splits their edges, and joined by the fill of a cut mostly theirs
    MR::FaceBitSet* crownFaces = nullptr;
    // a cut is split along the edge of `crownFaces` and each side filled on its own, and that edge is never a spike
    bool keepsCrownEdge = false;
    // with keepsCrownEdge: where the face outside the crown is one of these, the edge is not kept, and a cut crosses it
    const MR::FaceBitSet* crownEdgeLooseAt = nullptr;
    // markings such as the interproximal region: the fill of a cut not mostly crown takes the one it had most of
    std::vector<MR::FaceBitSet*> inheritedMarkings;
    const MR::FaceBitSet* keptFaces = nullptr; // never cut, however a cut grows: the scan's own folds on a later pass
    // the outer surface of the gingiva: cut only where its edges stretched, never for a crossing or a spike
    const MR::FaceBitSet* outerFaces = nullptr;
    // on a later pass, the faces the pass before cut: a larger cut is not made, and a fill is split to twice its cut
    size_t lastPassCutFaceCount = 0;
    bool leavesSelfIntersectionCutsOpen = false; // a cut with a self-intersecting face stays a hole
    bool measuresLongestEdge = false; // longestEdgeBefore and longestEdgeAfter are measured, for the log
};

// What one cleanup found and did.
struct CollarCleanup
{
    MR::FaceBitSet removedFaces;
    MR::FaceBitSet newFaces;
    size_t givenUpCutFaceCount = 0; // a later pass's cut larger than the one before: not made, so nothing removed
    int longEdgeFaceCount = 0;
    int selfIntersectingFaceCount = 0;
    int spikeFaceCount = 0;
    float longestEdgeBefore = 0.f;
    float longestEdgeAfter = 0.f;
    int stripFaceCount = 0;
    int islandFaceCount = 0;
    int droppedAtHolesFaceCount = 0;
    int keptAtCrownEdgeFaceCount = 0; // faces a cut reached round a kept stretch of the crown edge with, left uncut
    int bridgedRimCount = 0; // rims of a cut bridged to its first, so it is filled as a disk
    int relaxRevertedVertCount = 0;
    size_t crownFillFaceCount = 0; // of newFaces, those of cuts mostly of crown faces, which join the crowns
};

// The pairs of `faces` that cross each other, each with its lesser face first, in order.
[[nodiscard]] DENTALGEOMETRY_API MR::Expected<std::vector<MR::FaceFace>> findSelfIntersectingPairs(
    const MR::Mesh& mesh, const MR::FaceBitSet& faces );

// The faces of `faces` in a crossing that is not one of `zeroStagePairs`, given as findSelfIntersectingPairs gives
// them.
[[nodiscard]] DENTALGEOMETRY_API MR::Expected<MR::FaceBitSet> findNewSelfIntersections(
    const MR::Mesh& mesh, const MR::FaceBitSet& faces, const std::vector<MR::FaceFace>& zeroStagePairs );
// The pairs of findNewSelfIntersections.
[[nodiscard]] DENTALGEOMETRY_API MR::Expected<std::vector<MR::FaceFace>> findNewSelfIntersectingPairs(
    const MR::Mesh& mesh, const MR::FaceBitSet& faces, const std::vector<MR::FaceFace>& zeroStagePairs );
// The pairs of findNewCrossingsOfFill.
[[nodiscard]] DENTALGEOMETRY_API MR::Expected<std::vector<MR::FaceFace>> findNewCrossingPairsOfFill(
    const MR::Mesh& mesh, const MR::FaceBitSet& faces, const std::vector<MR::FaceFace>& zeroStagePairs,
    const MR::FaceBitSet& fill );

// The faces of `faces` newly crossing a face of `fill`, but for crossings with a fold the scan already had.
// Both faces of every pair.
[[nodiscard]] DENTALGEOMETRY_API MR::FaceBitSet facesInPairs( const std::vector<MR::FaceFace>& pairs );

[[nodiscard]] DENTALGEOMETRY_API MR::Expected<MR::FaceBitSet> findNewCrossingsOfFill(
    const MR::Mesh& mesh, const MR::FaceBitSet& faces, const std::vector<MR::FaceFace>& zeroStagePairs,
    const MR::FaceBitSet& fill );

// Cuts the over-stretched faces, the spikes and the `selfIntersectingFaces` of a moved zone out and fills them anew.
[[nodiscard]] DENTALGEOMETRY_API MR::Expected<CollarCleanup> cleanUpCollar(
    MR::Mesh& mesh, const MR::Mesh& zeroStageMesh, const MR::FaceBitSet& zone,
    const MR::FaceBitSet& selfIntersectingFaces, const CollarCleanupParams& params );

[[nodiscard]] DENTALGEOMETRY_API float longestEdge( const MR::Mesh& mesh, const MR::FaceBitSet& faces );
// The longest edge between two of `faces`.
[[nodiscard]] DENTALGEOMETRY_API float longestInnerEdge( const MR::Mesh& mesh, const MR::FaceBitSet& faces );

// Splits a fill down to `maxEdgeLen`, flipping no `rimEdges`, splitting no `unsplittableEdges`, flips as `fill` says.
void subdividePatch(
    MR::Mesh& mesh, MR::FaceBitSet& patch, MR::UndirectedEdgeBitSet& rimEdges,
    const MR::UndirectedEdgeBitSet& unsplittableEdges, const float maxEdgeLen, const int maxEdgeSplits,
    const std::vector<MR::FaceBitSet*>& maintainedRegions = {}, const CutFillParams& fill = {} );

} // namespace RealGingiva
