#pragma once
#include "exports.h"

#include "BaseRingLayout.h"
#include "Gingiva.h"
#include "RealGingivaMarkup.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRMesh.h"

#include <atomic>

namespace DataModel
{

enum class GingivaDeformerType
{
    // The zero-stage gingiva is shown as is on every stage.
    Static,
    // The margin rings are pinned where the teeth carry them and a laplacian solves for the gingiva between them.
    Laplacian,
    // The rings' motions blended by harmonic weights, then refined as rigid as possible: keeps the scan's detail.
    Arap,
    // Every point moves as the teeth nearest to it, by harmonic weights: the cheapest way to follow the teeth.
    FollowNearestTeeth
};

// What a deformed mesh has under the crowns.
enum class UnderToothFill
{
    // The patches filled on the zero stage, moved along with the rest.
    Moved,
    // Each patch dropped and the hole its moved margin leaves filled again.
    FilledAnew,
    // Filled again only under the teeth missing on the stage; the other patches moved along.
    FilledAnewWhereMissing,
    // The holes left open on screen: a debug view; what a stage bakes or exports keeps the zero-stage fill.
    Open
};

struct GingivaDeformerInput
{
    const MR::Mesh& zeroStageMesh;
    const RealGingivaMarkup& markup;
    const GingivaBasis& basis;
    // Jaw-local tooth transforms: the ones the zero-stage mesh was built with, and the target ones.
    const DentalContainer<MR::AffineXf3f>& zeroStageToothXfs;
    const DentalContainer<MR::AffineXf3f>& targetToothXfs;
    // true for the on-screen preview: the deformer logs less, and a debug fill left open stays on screen only.
    bool isRealTime = false;
    // The teeth with their roots, each in its own frame; without them the gingiva is free to cross the roots.
    const DentalContainer<const MR::Mesh*>* toothMeshes = nullptr;
    // Once set, the remesh stops before its next pass and the deform fails with MR::stringOperationCanceled().
    const std::atomic<bool>* cancelled = nullptr;
};

// Carries the zero-stage real gingiva onto a stage; implementations are in DentalGeometry/RealGingiva.
class IGingivaDeformer
{
public:
    virtual ~IGingivaDeformer() = default;

    virtual GingivaDeformerType type() const = 0;

    // Precomputes whatever is reused across stages. Called once per zero-stage model, before deforming.
    virtual MR::Expected<void> prepare(
        const MR::Mesh& zeroStageMesh, const RealGingivaMarkup& markup, const GingivaBasis& basis,
        const BaseRingLayout* baseRing = nullptr ) = 0; // none in a case saved before: the base goes with the teeth

    // Moves `points`, holding the zero-stage positions, to the requested stage. Thread-safe across stages.
    [[nodiscard]] virtual MR::Expected<void> deformPoints(
        const GingivaDeformerInput& input, MR::VertCoords& points ) const = 0;

    // A mesh of its own for consumers that need one, such as the export. Its topology is the zero stage's only while
    // changesTopology() is false.
    [[nodiscard]] MR::Expected<GingivaResult> deform( const GingivaDeformerInput& input ) const
    {
        GingivaResult deformed{ input.zeroStageMesh, input.markup.exportRegions, input.basis };
        if ( auto moved = deformPoints( input, deformed.mesh.points ); !moved )
            return MR::unexpected( std::move( moved.error() ) );
        deformed.mesh.invalidateCaches();
        if ( auto remeshed = remeshDeformed_( input, deformed ); !remeshed )
            return MR::unexpected( std::move( remeshed.error() ) );
        return deformed;
    }

    virtual UnderToothFill underToothFill() const { return UnderToothFill::Moved; }
    // Whether deform() hands back a topology of its own rather than the zero stage's.
    virtual bool changesTopology() const { return false; }
protected:
    // Changes the topology of the moved mesh, for an implementation that does.
    [[nodiscard]] virtual MR::Expected<void> remeshDeformed_(
        const GingivaDeformerInput& /*input*/, GingivaResult& /*deformed*/ ) const
    {
        return {};
    }
};

} // namespace DataModel
