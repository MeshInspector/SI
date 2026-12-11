#pragma once
#include "../exports.h"

#include "DataModel/DentalContainer.h"
#include "DataModel/GingivaBasis.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector.h"

#include <optional>

// The rings where the crowns were cut out of the gingiva, which is where every deformer takes hold: when a tooth moves,
// its ring is what the gingiva has to follow, and the rest of the region around it is what a deformer decides about.
namespace RealGingiva
{

struct MarginRing
{
    ToothID tooth;
    // Vertices of the ring on the zero-stage mesh, in ring order, less those another tooth's ring shares.
    std::vector<MR::VertId> verts;
};

// How the ring of a tooth missing between two present ones moves: as the first neighbour at the first neighbour's edge
// of the gap, as the second at the other edge, and as their blend in between - so it closes up with the space.
struct GapBlend
{
    MR::AffineXf3f firstMotion;
    MR::AffineXf3f secondMotion;
    // from the first neighbour towards the second, and where the gap runs along it, all on the zero stage
    MR::Vector3f axis;
    float gapStart = 0.f;
    float gapEnd = 0.f;
};

// The motion a tooth makes between the zero stage and the requested one.
struct RingMotion
{
    const MarginRing* ring = nullptr;
    // rigid; for a missing tooth the blend of its neighbours at the centre of its ring
    MR::AffineXf3f zeroToTarget;
    bool moves = false; // false only where the ring is left where it was
    bool toothMissing = false; // the tooth is not on the requested stage, so the ring only goes with its neighbours
    std::optional<GapBlend> gapBlend;

    // The rigid motion at a zero-stage point near the ring: the gap blend there if there is one, zeroToTarget if not.
    [[nodiscard]] DENTALGEOMETRY_API MR::AffineXf3f xfAt( const MR::Vector3f& zeroStagePoint ) const;
    // Where a zero-stage point near the ring goes.
    [[nodiscard]] DENTALGEOMETRY_API MR::Vector3f apply( const MR::Vector3f& zeroStagePoint ) const;
};

[[nodiscard]] DENTALGEOMETRY_API std::vector<MarginRing> collectMarginRings(
    const MR::MeshTopology& zeroStageTopology, const DentalContainer<MR::FaceBitSet>& underTooth );

constexpr int cNoTooth = -1;
constexpr int cSeveralTeeth = -2;

// The tooth whose crown ring each vertex is on, as an index into `teeth`; cSeveralTeeth where two crowns touched.
struct RingLabels
{
    std::vector<ToothID> teeth;
    MR::Vector<int, MR::VertId> toothOfVert;

    int toothOf( const MR::VertId v ) const { return v < toothOfVert.size() ? toothOfVert[v] : cNoTooth; }
};

[[nodiscard]] DENTALGEOMETRY_API RingLabels
labelRingVerts( const MR::MeshTopology& topology, const DentalContainer<MR::VertBitSet>& marginVerts );

// The edge of `crownFaces` against the other valid faces, the margin as the mesh has it now, as paths of edges.
[[nodiscard]] DENTALGEOMETRY_API std::vector<MR::EdgePath> findCrownEdgePaths(
    const MR::MeshTopology& topology, const MR::FaceBitSet& crownFaces );

// The vertices of all the rings together.
[[nodiscard]] DENTALGEOMETRY_API MR::VertBitSet collectRingVerts(
    const MR::MeshTopology& zeroStageTopology, const std::vector<MarginRing>& rings );

// The gingiva behind the most distal tooth of each quadrant, on its own side of the arch - nearer, along the occlusal
// plane, to the centre of its ring than to any other ring's - and none where that side of the scan ends at the tooth.
// A laplacian is singular without some fixed vertices, and this is the part of the arch a treatment rarely moves -
// pinning the whole rim of the deformable zone instead reads as a crease all along the cut. A molar distalised past
// `distalOffset` runs into the held zone.
[[nodiscard]] DENTALGEOMETRY_API MR::VertBitSet collectDistalAnchorVerts(
    const MR::Mesh& zeroStageMesh, const MR::VertBitSet& deformableVerts, const DataModel::GingivaBasis& basis,
    const std::vector<MarginRing>& rings, float distalOffset );

// One motion per ring, in ring order. A tooth missing on the requested stage - extracted, not yet there - has its ring
// follow the two nearest teeth that are there, one on either side where there is one, blended by distance: held where
// it was, it would pin the gingiva of a closing space while the teeth around it move in.
[[nodiscard]] DENTALGEOMETRY_API std::vector<RingMotion> computeRingMotions(
    const std::vector<MarginRing>& rings, const DentalContainer<MR::AffineXf3f>& zeroStageToothXfs,
    const DentalContainer<MR::AffineXf3f>& targetToothXfs, const MR::VertCoords& zeroStagePoints );

} // namespace RealGingiva
