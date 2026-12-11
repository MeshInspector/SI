#pragma once
#include "../exports.h"

#include "GingivaDeformers.h"
#include "MarginRings.h"
#include "StageSetCache.h"
#include "SurfaceSolve.h"
#include "ToothSockets.h"
#include "WallFollower.h"

#include "DataModel/DentalContainer.h"
#include "DataModel/IGingivaDeformer.h"

#include "MRMesh/MRFaceFace.h"
#include "MRMesh/MRHoleFillPlan.h"

#include <mutex>

namespace RealGingiva
{

// A hole the patch under a crown leaves, by one of its edges, and how it was triangulated on the zero stage.
struct UnderToothHoleFill
{
    MR::EdgeId holeEdge;
    MR::HoleFillPlan plan;
};

// What every deformer that follows the teeth shares: the margin rings the teeth carry, and the wall and the base that
// follow the moved surface. A deformer of its own only decides about the surface between the rings and the cut.
// Beyond that the base re-lays the patches under the crowns, re-solves what the deformation folded or stretched,
// keeps the gingiva off the roots and above the base plane and smooths what the extracted teeth left, all on the zero
// stage's topology; by the params it then fills under the crowns anew and cuts what the deformation stretched or made
// cross itself out of the collar, which changes the topology. Only the static deformer, the do-nothing baseline,
// derives from the interface directly.
class GingivaDeformerBase : public DataModel::IGingivaDeformer
{
public:
    DENTALGEOMETRY_API virtual MR::Expected<void> prepare(
        const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
        const DataModel::BaseRingLayout* baseRing = nullptr ) final;

    [[nodiscard]] DENTALGEOMETRY_API virtual MR::Expected<void> deformPoints(
        const DataModel::GingivaDeformerInput& input, MR::VertCoords& points ) const final;

    virtual DataModel::UnderToothFill underToothFill() const final { return params_.underToothFill; }
    virtual bool changesTopology() const final
    {
        return params_.underToothFill != DataModel::UnderToothFill::Moved || params_.cleanup.refillLongEdges ||
            params_.cleanup.fixSelfIntersections;
    }
protected:
    explicit GingivaDeformerBase( const DeformerParams& params ) : params_( params ) {}

    [[nodiscard]] DENTALGEOMETRY_API virtual MR::Expected<void> remeshDeformed_(
        const DataModel::GingivaDeformerInput& input, DataModel::GingivaResult& deformed ) const final;

    virtual MR::Expected<void> prepareSurface_(
        const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
        const std::vector<MarginRing>& rings ) = 0;

    // `points` come in at the zero stage, the base placed if the cut follows the teeth; at least one ring moves.
    [[nodiscard]] virtual MR::Expected<void> deformSurfacePoints_(
        const DataModel::GingivaDeformerInput& input, const std::vector<RingMotion>& motions,
        MR::VertCoords& points ) const = 0;

    // The set-up of the surface solve by params_.
    [[nodiscard]] SurfaceSolveSetup setUpSurfaceSolve_(
        const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
        const std::vector<MarginRing>& rings ) const;

    DeformerParams params_;
    // set by prepareSurface_: the vertices of the deformable zone its solve holds, such as the distal anchors
    MR::VertBitSet surfaceHeldVerts_;
private:
    void preparePostProcessing_(
        const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const MR::FaceBitSet& patches );
    // the patches' inner vertices move as their rings, which the surface step has moved, lay them out harmonically
    void relayUnderTooth_( const MR::Mesh& zeroStageMesh, MR::VertCoords& points ) const;
    // finds the faces of the deformable zone that turned over or whose edges stretched or shrank too far, and
    // re-solves them, widened, with the crown rings and the edge of the zone held
    void untangle_( const MR::Mesh& zeroStageMesh, MR::VertCoords& points ) const;
    // the sockets of the teeth with a socket of their own that the stage has not got
    [[nodiscard]] MR::FaceBitSet collectMissingSockets_( const DataModel::GingivaDeformerInput& input ) const;
    // the smoother of this set of sockets, prepared on its first use; any thread
    [[nodiscard]] std::shared_ptr<const SocketSmoother> findSocketSmoother_(
        const MR::Mesh& zeroStageMesh, const MR::FaceBitSet& missingSockets ) const;
    // pushes the gingiva and the wall back off the roots the teeth carried into them
    void keepClearOfRoots_( const DataModel::GingivaDeformerInput& input, MR::VertCoords& points ) const;
    // lifts what went under the base plane back above it, last, so no step before it takes anything under again
    void keepAboveBase_( const DataModel::GingivaDeformerInput& input, MR::VertCoords& points ) const;

    [[nodiscard]] MR::Expected<void> prepareRemeshing_(
        const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const MR::FaceBitSet& patches );
    // what each moved patch under a crown becomes, by params_.underToothFill; gives the patches of the missing teeth
    [[nodiscard]] MR::Expected<MR::FaceBitSet> remeshUnderTooth_(
        const DataModel::GingivaDeformerInput& input, DataModel::GingivaResult& deformed ) const;

    // set when prepare got through, so a deform never runs on what a failed or missing prepare left
    bool prepared_ = false;
    std::vector<MarginRing> rings_;
    // shared by the solvers below instead of a copy each
    std::shared_ptr<const MR::MeshTopology> zeroStageTopology_;
    WallFollower wallFollower_;
    std::unique_ptr<GeometryUtils::DisplacementSmoother> underToothSmoother_;
    MR::FaceBitSet deformableFaces_;
    // the crown rings, the edge of the deformable zone and what the surface holds: what the untangling never moves
    MR::VertBitSet heldVerts_;
    // the deformable zone and the wall above the base, without the crown rings and what lies under the crowns
    MR::VertBitSet rootClearedVerts_;
    // all but the base ring, on the base plane already, and the crown rings, which go with their teeth
    MR::VertBitSet baseClearedVerts_;
    // the trimline, the crease between the scan and the wall that smoothing would round off
    MR::VertBitSet trimlineVerts_;
    // per tooth, smoothed on the stages it is missing from, down the wall too by params_.sockets.smoothCutLine
    DentalContainer<MR::FaceBitSet> toothSockets_;
    // one per set of missing sockets met so far, prepared once and shared by the stages lacking that set
    mutable StageSetCache<MR::FaceBitSet, SocketSmoother> socketSmoothers_;
    // along the surface from the crown rings, as far as the root clearance tapers
    MR::VertScalars marginDistances_;
    // the longest edge inside the zero-stage patches: they were split down to it, and a refill is too
    float refillEdgeLength_ = 0.f;
    DentalContainer<std::vector<UnderToothHoleFill>> refillPlans_;
    // the deformable zone without the patches under the crowns
    MR::FaceBitSet collarFaces_;
    float collarEdgeLength_ = 0.f;
    // the crossings the zero stage's deformable zone already had, which the cleanup leaves alone, in order
    std::vector<MR::FaceFace> zeroStageSelfIntersectionPairs_;
};

} // namespace RealGingiva
