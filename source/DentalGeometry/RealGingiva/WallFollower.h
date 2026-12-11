#pragma once
#include "../exports.h"

#include "MarginRings.h"
#include "StageSetCache.h"

#include "DataModel/BaseRingLayout.h"
#include "DataModel/IGingivaDeformer.h"

#include "Geometry/DisplacementSmoother.h"

#include <atomic>
#include <memory>
#include <mutex>

namespace RealGingiva
{

// Where a vertex of the base lies on the ring of slices: on the segment from slice to the next, share of the way along.
struct BaseRingPlace
{
    size_t slice = 0;
    float share = 0.f;
};

// Carries the wall and the base under it onto a stage. Teeth often travel far enough that a base ring left where the
// zero stage put it no longer sits under its own crowns, so the ring follows the teeth over it while staying on its own
// plane, and the wall between the two moved rings is re-solved.
class WallFollower
{
public:
    // A markup without a wall leaves the follower idle rather than failing, so a deformer prepared against a bare zero
    // stage is still usable. `zeroStageTopology` is the zero stage's, shared with the other solvers of the deformer;
    // the teeth's pull on the base is blended along its ring over `baseSmoothingRadius` mm, so the base moves smoothly.
    // With `baseRing`, and the base lying on it, the base is laid out anew on each stage instead, as the fake one's,
    // its move blended along the ring the same way.
    DENTALGEOMETRY_API MR::Expected<void> prepare(
        const MR::Mesh& zeroStageMesh, const std::shared_ptr<const MR::MeshTopology>& zeroStageTopology,
        const DataModel::RealGingivaMarkup& markup, const std::vector<MarginRing>& rings,
        const float baseSmoothingRadius, const DataModel::BaseRingLayout* baseRing = nullptr );

    // The base ring laid out around the stage's teeth, for placeBase and follow; empty unless laysOutBaseRing().
    DENTALGEOMETRY_API std::vector<MR::Vector3f> layOutStageBaseRing(
        const DataModel::GingivaDeformerInput& input ) const;

    // Puts the base ring on its plane where the teeth carry it, from the zero stage; idempotent.
    DENTALGEOMETRY_API void placeBase(
        const DataModel::GingivaDeformerInput& input, const std::vector<RingMotion>& motions,
        const std::vector<MR::Vector3f>& stageBaseRing, MR::VertCoords& points ) const;

    // `points` already carry the deformed surface; the wall and the base are updated in place. `motions` are those of
    // the rings it was prepared with, in their order.
    DENTALGEOMETRY_API void follow(
        const DataModel::GingivaDeformerInput& input, const std::vector<RingMotion>& motions,
        const std::vector<MR::Vector3f>& stageBaseRing, MR::VertCoords& points ) const;

    bool isIdle() const { return baseRingVerts_.empty(); }
    // Whether the base is laid out on each stage rather than carried by the teeth's pull.
    bool laysOutBaseRing() const { return baseRing_.has_value(); }
private:
    // false when a base vertex lies off the ring the zero stage laid out
    bool placeOnBaseRing_( const MR::VertCoords& zeroStagePoints, const DataModel::BaseRingLayout& baseRing );
    void layBaseOnStageRing_(
        const DataModel::GingivaDeformerInput& input, const std::vector<MR::Vector3f>& stageBaseRing,
        MR::VertCoords& points ) const;
    void carryBaseByRings_(
        const DataModel::GingivaDeformerInput& input, const std::vector<RingMotion>& motions,
        MR::VertCoords& points ) const;
    void logStageRingFailure_( size_t stageRingSize ) const;
    std::vector<float> computeRingDistances_( const MR::Mesh& zeroStageMesh ) const;
    // computed on the first call, as a base laid out on each stage needs them only where a stage fails to lay it out
    std::shared_ptr<const std::vector<float>> findRingDistances_( const MR::Mesh& zeroStageMesh ) const;
    // per base vertex, how much each ring carries it; the rings marked missing carry nothing
    std::vector<float> computeRingWeights_(
        const MR::Mesh& zeroStageMesh, const std::vector<bool>& missingRings ) const;
    // computed once per set of missing rings
    std::shared_ptr<const std::vector<float>> findRingWeights_(
        const MR::Mesh& zeroStageMesh, const std::vector<bool>& missingRings ) const;
    void untangleBaseLoops_( const MR::Vector3f& occlusalDir, MR::VertCoords& points ) const;

    std::vector<MR::VertId> baseRingVerts_;
    std::optional<DataModel::BaseRingLayout> baseRing_;
    std::vector<BaseRingPlace> baseRingPlaces_; // per vertex of baseRingVerts_
    // each loop of the base ring as indices into baseRingVerts_, in the order the loop runs
    std::vector<std::vector<size_t>> baseLoops_;
    // carries the bottom's own vertices off its ring by the ring's displacement
    std::unique_ptr<GeometryUtils::DisplacementSmoother> bottomSmoother_;
    size_t ringCount_ = 0;
    std::vector<std::vector<MR::VertId>> ringVerts_; // of each margin ring, in the order of the motions
    // [baseRingIdx * ringCount_ + ringIdx]: from that ring to that base vertex over the surface
    mutable std::mutex ringDistancesMutex_;
    mutable std::shared_ptr<const std::vector<float>> ringDistances_;
    float baseSmoothingRadius_ = 0.f;
    // per set of missing rings, [baseRingIdx * ringCount_ + ringIdx]: how much that ring carries that base vertex
    mutable StageSetCache<std::vector<bool>, std::vector<float>> ringWeights_;
    mutable std::atomic<bool> stageRingFailureLogged_ = false;
    // checked on every stage: a face turned over shows the base ring folded
    std::vector<MR::FaceId> bottomFaces_;
    std::unique_ptr<GeometryUtils::DisplacementSmoother> wallSmoother_;
};

} // namespace RealGingiva
