#pragma once
#include "exports.h"

#include "ColorizeGum.h"
#include "RealGingiva/GingivaDeformers.h"

#include "DataModel/FakeGingiva.h"

#include <optional>

namespace DataModel
{
class RealGingiva;
class ZeroStageGingiva;
} // namespace DataModel

// A gingiva built off main thread, for Gingiva::apply to put on its object
struct GingivaData
{
    std::shared_ptr<DataModel::Gingiva> gingiva;
    std::shared_ptr<MR::Mesh> mesh;
    DataModel::GingivaRegions regions;
    MR::Vector<MR::UVCoord, MR::VertId> uvColorMap;
    // instead of the mesh, for a real gingiva: its zero stage and the moved points, the topology kept
    std::shared_ptr<const DataModel::ZeroStageGingiva> zeroStage;
    MR::VertCoords points;
    // shown on the zero-stage topology for speed though the deformer would remesh it
    bool remeshPending = false;
};

// @p params with what the configuration says of every fake gingiva: the heuristics and the crowding of
// technical.Gingiva, and the margin pivot softness where the preset gives none
DENTALGEOMETRY_API FakeGingivaGeneratorParams fakeGingivaParamsFromConfig( FakeGingivaGeneratorParams params );

// The fake gingiva of the jaw, made if the jaw has teeth and none yet: on the base of the jaw, with the default preset
// of the configuration. One the case has takes its base out of the old place and the settings of the configuration.
// Null with no jaw, or no teeth to stand around; its mesh is not built here
DENTALGEOMETRY_API std::shared_ptr<DataModel::FakeGingiva> ensureFakeGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

// What a model of the gingiva needs to build a stage beyond the pair
struct StageGingivaOptions
{
    // real: the deformers prepared once and kept; none - prepared for each call
    std::shared_ptr<RealGingiva::PreparedDeformers> realPrepared;
    // fake: the teeth it stands around
    DataModel::ExactToothType fakeToothType = DataModel::ExactToothType::Any;
    // fake: the generator parameters it builds with; none - those of the gingiva
    std::optional<FakeGingivaGeneratorParams> fakeParams;
};

// The gingiva of @p type of the jaw on @p stage, around the teeth presented on it at their keyframes: what DataModel's
// generatePerStageMesh builds through the builder installStageGingivaBuilder gives it
DENTALGEOMETRY_API MR::Expected<DataModel::GingivaResult> buildStageGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const DataModel::GingivaType type,
    const int stage, const bool isRealTime, const StageGingivaOptions& options = {} );

// The fake gingiva of the jaw on @p stage built from these margins and tuning, not from its object, which may be absent
DENTALGEOMETRY_API MR::Expected<DataModel::GingivaResult> buildFakeStageGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const int stage,
    const DentalContainer<MR::Contour3f>& margins, const FakeGingivaGeneratorParams& params,
    const DataModel::ExactToothType toothType, const bool isRealTime );

// Lets generatePerStageMesh build each gingiva of @p type in the pair; call again for a newly added one. By type: each
// model is served by whoever keeps what it needs, which another must not overwrite
DENTALGEOMETRY_API void installStageGingivaBuilder(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::GingivaType type,
    StageGingivaOptions options = {} );

// With SaveStageGingivaToOtp, while it lives: a default builder for each gingiva of the revisions without one
class StageGingivaBuildersForPrintOtp
{
public:
    DENTALGEOMETRY_API explicit StageGingivaBuildersForPrintOtp(
        const std::vector<std::shared_ptr<DataModel::JawPair>>& revisions );
    // The revisions by their uids, as revisionsForViewerPreview gives them
    DENTALGEOMETRY_API explicit StageGingivaBuildersForPrintOtp( const std::unordered_set<std::string>& revisionUids );
    DENTALGEOMETRY_API ~StageGingivaBuildersForPrintOtp();
    StageGingivaBuildersForPrintOtp( const StageGingivaBuildersForPrintOtp& ) = delete;
    StageGingivaBuildersForPrintOtp& operator=( const StageGingivaBuildersForPrintOtp& ) = delete;
private:
    std::vector<std::shared_ptr<DataModel::Gingiva>> installedTo_;
};

// @p colorGumParams: colours the gingiva by them, none - not coloured. A copy: a worker reads no setting
DENTALGEOMETRY_API MR::Expected<GingivaData> generateFakeGingivaData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const std::shared_ptr<DataModel::FakeGingiva>& fakeGingiva,
    const std::optional<ColorGumParams>& colorGumParams, const bool isRunTime );

// The jaw's real gingiva after its teeth moved, remeshed only if allowed; shownTeethTransforms recolours what moved.
DENTALGEOMETRY_API MR::Expected<GingivaData> generateRealGingivaData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, RealGingiva::PreparedDeformers* preparedDeformers,
    const std::optional<ColorGumParams>& colorGumParams, const bool remeshAllowed,
    const DentalContainer<MR::AffineXf3f>* shownTeethTransforms = nullptr );

// What generateRealGingivaData reads from the data model and the settings, copied so that a worker reads none of them.
struct RealGingivaDataSource
{
    // only handed on, for the main thread to show the result on
    std::shared_ptr<DataModel::RealGingiva> realGingiva;
    std::shared_ptr<const DataModel::ZeroStageGingiva> zeroStage;
    // of the presented teeth only
    DentalContainer<MR::AffineXf3f> teethTransforms;
    // none - not coloured
    std::optional<ColorGumParams> colorGumParams;
    RealGingiva::DeformSource deformSource;
};

// The source of the jaw's real gingiva with these teeth at these transforms; main thread.
DENTALGEOMETRY_API MR::Expected<RealGingivaDataSource> collectRealGingivaDataSource(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, RealGingiva::PreparedDeformers* preparedDeformers,
    const std::optional<ColorGumParams>& colorGumParams );

// generateRealGingivaData from a source; a worker may call it unless shownTeethTransforms asks to read the shown mesh.
DENTALGEOMETRY_API MR::Expected<GingivaData> generateRealGingivaData(
    const RealGingivaDataSource& source, const bool remeshAllowed,
    const DentalContainer<MR::AffineXf3f>* shownTeethTransforms = nullptr );

// The gingiva of the model the jaw is set to: the real one through preparedDeformers, else the fake one.
DENTALGEOMETRY_API MR::Expected<GingivaData> generateGingivaData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, RealGingiva::PreparedDeformers* preparedDeformers,
    const std::optional<ColorGumParams>& colorGumParams, const bool remeshAllowed );
