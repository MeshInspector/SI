#pragma once
#include "../exports.h"

#include "SurfaceSolve.h"

namespace RealGingiva
{

// The zero stage moved by the motions of its margin rings, for the deformers that build on it. Each ring gets a
// harmonic weight, with cotangent edge weights, over the region a surface solve frees, and the rings' motions are
// blended as dual quaternions: rotations blend as rotations, so two neighbouring teeth turning apart do not collapse
// the gingiva between them, and what the weights leave over belongs to the identity, so the far gingiva stays where it
// is on its own. The ring of a missing tooth, which closes up with its gap, moves at every vertex as its own vertices
// nearby do.
class RingMotionBlending
{
public:
    // A vertex is carried by this many of its heaviest rings at most; the rest of its weight is the identity's.
    static constexpr size_t cMaxRingsPerVert = 4;

    struct RingWeight
    {
        uint32_t ringIndex = 0;
        float weight = 0.f;
    };
    // the heaviest rings of a vertex, from the heaviest down
    using VertRingWeights = std::array<RingWeight, cMaxRingsPerVert>;

    DENTALGEOMETRY_API MR::Expected<void> prepare(
        const MR::VertCoords& zeroStagePoints, const std::vector<MarginRing>& rings,
        const SurfaceSolveSetup& solveSetup );

    // Writes the blended scan into `points`, the moving rings exactly where their teeth carry them.
    DENTALGEOMETRY_API void apply(
        const MR::VertCoords& zeroStagePoints, const std::vector<RingMotion>& motions, MR::VertCoords& points ) const;

    // The scan vertices apply writes: the deformable zone without the distal anchors and the pieces nothing holds.
    const MR::VertBitSet& blendedVerts() const { return blendedVerts_; }
private:
    MR::VertBitSet blendedVerts_;
    // the vertices of blendedVerts_ in order, and the heaviest rings of each
    std::vector<MR::VertId> blendedVertList_;
    std::vector<VertRingWeights> blendedVertRingWeights_;
};

} // namespace RealGingiva
