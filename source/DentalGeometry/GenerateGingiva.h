#pragma once

// [todo:] MSVS drops DENTALGEOMETRY_EXPORTS definition if "exports.h" is included as usually.
// looks very strange and mysterious - investigate this.
// thus, here is local redifinition of similar macros to be able export API via dll

#ifdef _WIN32
#define GENERATE_GINGIVA_API __declspec( dllexport )
#else
#define GENERATE_GINGIVA_API __attribute__( ( visibility( "default" ) ) )
#endif

#include "FakeGingivaAdditionalProcessing.h"
#include "GingivaBase.h"

#include "DataModel/CrowdingDetectionSettings.h"
#include "DataModel/CrowdingGingivaSettings.h"

#include "Geometry/ArchPointOrdering.h"

#include "MRMesh/MRMeshFwd.h"

#include <memory>

class IArchForm;

namespace DentalUtils
{

struct GingivaGeneratorParams
{
    // base params
    MR::Vector3f occlusalDirection; // occlusal direction of a whole jaw
    MR::Vector3f occlusalPlanePoint; // point on the occlusal plane of a whole jaw

    // post-process params
    bool closeBottom{ true };

    // optional bitsets to calculate
    MR::UndirectedEdgeBitSet* optOutBottomEdges{
        nullptr }; // optional output bottom edges, useful to enable creases rendering
    MR::FaceBitSet* optOutCrownsAreaFaces{ nullptr }; // optional output faces of "filled" initial contours (margins)
    MR::FaceBitSet* optOutInterproximalAreaFaces{
        nullptr }; // optional output IPA faces between the initial adjacent contours (teeth gaps)
    MR::FaceBitSet* optOutWallsFaces{ nullptr }; // optional output walls faces (between the margins' side and the
                                                 // bottom), possible self-intersections are expected
    MR::FaceBitSet* optOutBottomFaces{
        nullptr }; // optional output bottom faces (might be not null, but empty if closeBottom = false)

    // shape params
    float baseOcclusalShift{ 0.0f }; // desired distance of base from the occlusal plane along occlusal direction
    float baseWidth{ 0.0f }; // width of the base shape (should be more than zero)
    float baseLingualShift{ 0.0f }; // amount of base shift in lingual direction

    // detalization params, minimum 2 for each
    MR::Vector2i marginGridResolution = MR::Vector2i( 6, 6 );
    int teethGapGridXResolution = 6;
    int gingivaGridZResolution = 15;

    // debug params
    float bezier1ZRatio_{ 0.0f };
    float bezier1OffsetRatio_{ 0.12f };
    float bezier2ZRatio_{ 0.1f };
    float bezier2OffsetRatio_{ 0.15f };
    float gapSmoothingRate_{ 1.0f };

    // Post-Bezier heuristic passes applied to the wall layer samples and guide-curve
    // control points (laplacian ring smoothing + arch-monotonic projection). Contains the
    // on/off Toggles (serialized into presets/cases) and numeric Settings (overwritten
    // from the plugin's config-backed copy on each generation). See
    // FakeGingivaAdditionalProcessing::Params for the documented sub-fields.
    FakeGingivaAdditionalProcessing::Params heuristics;

    // Heavy-crowding support. The detection settings are the same ones the trimline measures
    // with; the gingiva ones say how the wall reacts (see bridgeCrowdedSlices).
    DataModel::CrowdingDetectionSettings crowdingDetection;
    DataModel::CrowdingGingivaSettings crowdingGingiva;
};

// generate gingiva mesh based on input margins grids and parameters
// margins grids should be in correct order (from left to right in top view (from occlusal direction))
// each grid should be it required format (see prepareMarginGrids for details);
// archForm is optional; when provided and enforceArchMonotonicCurves is true, the archForm
// scalar coordinate is used to prevent projected guide curves from crossing.
GENERATE_GINGIVA_API MR::Expected<MR::Mesh> generateGingivaMesh(
    const MR::Contours3f& marginGrids, const GingivaGeneratorParams& params,
    const std::shared_ptr<IArchForm>& archForm = nullptr );

// takes margins in any order, and prepares ordered grid points on them in `generateGingivaMesh` format:
// for each result grid: [0; (gridResolution.x -1)] - buccal points from left to right in top view (from occlusal
// direction)
//                       [( gridResolution.x - 1 ); ( gridResolution.x + gridResolution.y - 2 )] right side points in
//                       top view (from occlusal direction)
//                       [( gridResolution.x + gridResolution.y - 2 ); ( 2*gridResolution.x + gridResolution.y - 3 )]
//                       lingual side points from right to left in top view (from occlusal direction)
//                       [( 2*gridResolution.x + gridResolution.y - 3 ); ( 2* gridResolution.x + 2*gridResolution.y - 4
//                       )] left side points in top view (from occlusal direction)

// (key, index) of the centers in arch order by the key, which is downgraded where it cannot be used; as given then.
GENERATE_GINGIVA_API std::vector<std::pair<float, int>> orderCentersAlongArch(
    const std::vector<MR::Vector3f>& centers, const IArchForm* archForm, ArchPointOrdering ordering,
    ArchPointOrdering& effectiveOrdering );

// The base ring as the generator lays it out; the crowding corrections only where they are asked for.
GENERATE_GINGIVA_API GingivaBase::Params makeBaseParams( const GingivaGeneratorParams& params, bool correctCrowding );

// The wall profile of a margin slice; profileOfSlice eases it in the gaps by params.gapSmoothingRate_.
GENERATE_GINGIVA_API GingivaBase::ProfileRatios makeMarginProfile( const GingivaGeneratorParams& params );

// Without an archForm, and for ByToothIndex, the margins keep the order they arrived in.
// pivotSoftness (mm) > 0 puts each grid corner at the weighted mean of the near-extreme margin points.
GENERATE_GINGIVA_API MR::Expected<MR::Contours3f> prepareMarginGrids(
    const MR::Contours3f& margins, const MR::Vector2i& gridResolution, const MR::Vector3f& occlusalDir,
    bool uniformizeDensity, const std::shared_ptr<IArchForm>& archForm = nullptr,
    ArchPointOrdering ordering = ArchPointOrdering::ByToothIndex, float pivotSoftness = 0.f );

} // namespace DentalUtils
