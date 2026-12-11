#pragma once
#include "../exports.h"

#include "CollarCleanup.h"

#include "DataModel/IGingivaDeformer.h"
#include "DataModel/JawType.h"
#include "DataModel/RealGingivaParams.h"

#include "Utils/Reflection.h"

namespace DataModel
{
class JawPair;
class ZeroStageGingiva;
} // namespace DataModel

namespace RealGingiva
{

using DataModel::DeformerParams;

// technical.Plugins.RealGingiva.deformation: the deformer a newly built real gingiva gets, and the deformers' tuning.
struct DeformationParams
{
    DataModel::GingivaDeformerType deformer = DataModel::GingivaDeformerType::Laplacian;
    DeformerParams tuning;

    MLHELPERS_REFLECTED( ( deformer )( tuning ) )
};

using DataModel::loadDeformerParams;

// The deformer the jaw's new real gingiva gets: the one its present real gingiva has, so a rebuild keeps the choice,
// else `configured`.
[[nodiscard]] DENTALGEOMETRY_API DataModel::GingivaDeformerType chooseDeformerType(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, DataModel::GingivaDeformerType configured );

// Never returns nullptr.
DENTALGEOMETRY_API std::shared_ptr<DataModel::IGingivaDeformer> makeDeformer(
    const DataModel::GingivaDeformerType type, const DeformerParams& params );

// makeDeformer prepared on the zero stage; falls back to the static deformer when preparing fails.
DENTALGEOMETRY_API std::shared_ptr<const DataModel::IGingivaDeformer> makePreparedDeformer(
    const DataModel::GingivaDeformerType type, const DeformerParams& params, const MR::Mesh& zeroStageMesh,
    const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
    const DataModel::BaseRingLayout* baseRing = nullptr );
// A deformer a jaw's real gingiva asks for: its type and tuning on that zero stage.
struct DeformerRequest
{
    JawType jawType = JawType::Upper;
    std::shared_ptr<const DataModel::ZeroStageGingiva> zeroStage;
    DataModel::GingivaDeformerType type = DataModel::GingivaDeformerType::Static;
    DeformerParams params;
};

// The same for the request.
DENTALGEOMETRY_API std::shared_ptr<const DataModel::IGingivaDeformer> makePreparedDeformer(
    const DeformerRequest& request );

// The deformers of the real gingivas of these jaws, read from the data model; a jaw with no zero stage asks for none.
[[nodiscard]] DENTALGEOMETRY_API std::vector<DeformerRequest> collectDeformerRequests(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<JawType>& jawTypes );

// Cache of prepared deformers: one zero stage per jaw, every deformer type of it, revisions sharing its mesh prepared
// once.
class PreparedDeformers
{
public:
    // Thread-safe; prepares on the first request. A zero stage the jaw left behind (a rebuild, an undo) is dropped with
    // its deformers, so the history holding it does not hold them. Two jaws prepare at once.
    DENTALGEOMETRY_API std::shared_ptr<const DataModel::IGingivaDeformer> get( const DeformerRequest& request );

    // Whether get() answers without preparing. Thread-safe, never waits for a preparation.
    [[nodiscard]] DENTALGEOMETRY_API bool isPrepared( const DeformerRequest& request ) const;
private:
    struct JawDeformers
    {
        std::weak_ptr<const MR::Mesh> zeroStageMesh;
        DeformerParams params;
        // held while preparing, so one type of a zero stage is prepared once
        std::mutex prepareMutex;
        // guarded by PreparedDeformers::mutex_
        std::map<DataModel::GingivaDeformerType, std::shared_ptr<const DataModel::IGingivaDeformer>> byType;
    };

    // the jaw's entry for this zero stage and tuning, made anew when the jaw has moved to others
    std::shared_ptr<JawDeformers> findOrAddJawDeformers_( const DeformerRequest& request );
    std::shared_ptr<const DataModel::IGingivaDeformer> findPrepared_(
        const JawDeformers& jawDeformers, const DataModel::GingivaDeformerType type ) const;
    mutable std::mutex mutex_;
    std::map<JawType, std::shared_ptr<JawDeformers>> byJaw_;
};

// The jaw's real gingiva after its teeth moved to these jaw-local transforms; its tooth not among them is missing.
DENTALGEOMETRY_API MR::Expected<DataModel::GingivaResult> deformRealGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::AffineXf3f>& targetToothXfs, PreparedDeformers* preparedDeformers = nullptr );

// What the shown gingiva gets: the moved points of the zero-stage topology, or a mesh of its own.
struct ShownGingivaDeform
{
    MR::VertCoords points;
    std::optional<DataModel::GingivaResult> remeshed;
    // the points were given though the deformer would remesh: the gingiva is still to be shown in full
    bool remeshPending = false;
};

// What one deform of a jaw's real gingiva reads from the data model, copied so that a worker needs no pair.
struct DeformSource
{
    JawType jawType = JawType::Upper;
    std::shared_ptr<const MR::Mesh> zeroStageMesh;
    DataModel::RealGingivaMarkup markup;
    DataModel::GingivaBasis basis;
    DentalContainer<MR::AffineXf3f> zeroStageToothXfs;
    std::shared_ptr<const DataModel::IGingivaDeformer> deformer;
    DentalContainer<MR::AffineXf3f> jawTargetToothXfs;
    DentalContainer<std::shared_ptr<const MR::Mesh>> toothMeshes;
    // set by the owner of a background deform to stop its remesh; outlives the deform
    const std::atomic<bool>* cancelled = nullptr;

    // Copies the tooth meshes, out of reach of an edit in place, for a worker; main thread.
    DENTALGEOMETRY_API void copyToothMeshes();
    // The tooth meshes in the form the deformer input and the colouring take; valid while this source lives.
    DentalContainer<const MR::Mesh*> viewToothMeshes() const
    {
        DentalContainer<const MR::Mesh*> toothMeshViews;
        for ( const ToothID toothId : toothMeshes.index() )
            toothMeshViews[toothId] = toothMeshes[toothId].get();
        return toothMeshViews;
    }
};

// The jaw's DeformSource for these target transforms; without preparedDeformers its deformer is prepared anew.
[[nodiscard]] DENTALGEOMETRY_API MR::Expected<DeformSource> collectDeformSource(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::AffineXf3f>& targetToothXfs, PreparedDeformers* preparedDeformers );

// deformRealGingiva for the preview, which logs less; it remeshes only when allowed, else gives the points alone.
DENTALGEOMETRY_API MR::Expected<ShownGingivaDeform> deformShownRealGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::AffineXf3f>& targetToothXfs, PreparedDeformers* preparedDeformers,
    const bool remeshAllowed );
// The same from a source collected before; reads nothing of the data model, so a worker may call it.
DENTALGEOMETRY_API MR::Expected<ShownGingivaDeform> deformShownRealGingiva(
    const DeformSource& source, const bool remeshAllowed );

// deformRealGingiva to the stage keyframes; without preparedDeformers the deformer is prepared for this call only.
DENTALGEOMETRY_API MR::Expected<DataModel::GingivaResult> buildStageGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const int stage,
    PreparedDeformers* preparedDeformers = nullptr );

// Lets DataModel's generatePerStageMesh build every real gingiva of the pair; call again for a newly added one.
DENTALGEOMETRY_API void installStageGingivaBuilder(
    const std::shared_ptr<DataModel::JawPair>& jawPair, std::shared_ptr<PreparedDeformers> preparedDeformers );

} // namespace RealGingiva
