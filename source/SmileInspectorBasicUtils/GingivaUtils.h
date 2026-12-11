#pragma once
#include "exports.h"

#include "DentalGeometry/ColorizeGum.h"
#include "DentalGeometry/RealGingiva/GingivaDeformers.h"

namespace DataModel
{
class RealGingiva;
class ZeroStageGingiva;
} // namespace DataModel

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

BASICUTILS_API MR::Expected<GingivaData> generateFakeGingivaData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const std::shared_ptr<DataModel::FakeGingiva>& fakeGingiva,
    const bool colorize, const bool isRunTime );

// The jaw's real gingiva after its teeth moved, remeshed only if allowed; shownTeethTransforms recolours what moved.
BASICUTILS_API MR::Expected<GingivaData> generateRealGingivaData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, RealGingiva::PreparedDeformers* preparedDeformers,
    const bool colorize, const bool remeshAllowed,
    const DentalContainer<MR::AffineXf3f>* shownTeethTransforms = nullptr );

// What generateRealGingivaData reads from the data model and the settings, copied so that a worker reads none of them.
struct RealGingivaDataSource
{
    // only handed on, for the main thread to show the result on
    std::shared_ptr<DataModel::RealGingiva> realGingiva;
    std::shared_ptr<const DataModel::ZeroStageGingiva> zeroStage;
    // of the presented teeth only
    DentalContainer<MR::AffineXf3f> teethTransforms;
    ColorGumParams colorGumParams;
    RealGingiva::DeformSource deformSource;
};

// The source of the jaw's real gingiva with these teeth at these transforms; main thread.
BASICUTILS_API MR::Expected<RealGingivaDataSource> collectRealGingivaDataSource(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, RealGingiva::PreparedDeformers* preparedDeformers );

// generateRealGingivaData from a source; a worker may call it unless shownTeethTransforms asks to read the shown mesh.
BASICUTILS_API MR::Expected<GingivaData> generateRealGingivaData(
    const RealGingivaDataSource& source, const bool colorize, const bool remeshAllowed,
    const DentalContainer<MR::AffineXf3f>* shownTeethTransforms = nullptr );

// The gingiva of the model the jaw is set to: the real one through preparedDeformers, else the fake one.
BASICUTILS_API MR::Expected<GingivaData> generateGingivaData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, RealGingiva::PreparedDeformers* preparedDeformers,
    const bool colorize, const bool remeshAllowed );

// this method should be called only in the main thread!!!
BASICUTILS_API void flushGingivaData( GingivaData& gingivaData );
// Main thread only.
BASICUTILS_API void flushGingivaData( std::vector<GingivaData>& gingivaDatas );

// Flushes at once on the main thread, from a worker posts the flush to the command loop.
BASICUTILS_API void flushGingivaDataOnMainThread( std::vector<GingivaData> gingivaDatas );

BASICUTILS_API MR::Expected<void> generateFakeGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const std::shared_ptr<DataModel::FakeGingiva>& fakeGingiva,
    const bool colorize, const bool isRunTime );

// The teeth of the event a gingiva has to follow: moved, remeshed, cut anew, appeared or gone on the active stage.
BASICUTILS_API DentalBitset collectTeethGingivaFollows(
    const Event& event, const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::ExactToothType toothType );
