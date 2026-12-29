#pragma once

#include "exports.h"

#include "DataModel/DentalContainer.h"
#include "DataModel/FakeGingiva.h"
#include "DataModel/JawPair.h"

#include "Geometry/FixSelfIntersections.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRProgressCallback.h"

#include <map>
#include <optional>
#include <vector>

namespace CaseExport
{

struct CutRootsByGingivaParams
{
    float sinkDepth = 0.05f; // mm, how deep a protruding root vertex is pushed under the gingiva surface
    bool smoothRootShape = true; // reshape the whole root, not only the protruding vertices
    int crownProtectionExpansion = 1; // triangles, how far the protected crown zone grows past the marginline
    int maxPasses = 3; // reshaping can push a neighbour vertex out, so passes repeat until nothing protrudes
    float foldedZoneRadius = 1.5f; // mm, the normal is averaged over this much around a gingiva self-intersection
    FixSelfIntersections::RelaxSelfIntersectionsParams relaxSelfIntersectionsParams;
    MLHELPERS_REFLECTED(("SinkDepth", sinkDepth)("SmoothRootShape", smoothRootShape)
        ("CrownProtectionExpansion", crownProtectionExpansion)("MaxPasses", maxPasses)
        ("FoldedZoneRadius", foldedZoneRadius)("RelaxSelfIntersectionsParams", relaxSelfIntersectionsParams))
};

// Gingiva a tooth has to stay under on one stage, the transform brings the tooth into the gingiva space.
struct ToothStageGingiva
{
    MR::AffineXf3f toothToGingivaXf;
    const MR::Mesh* gingivaMesh = nullptr;
};

// New vertex positions per tooth, in the tooth local space; holds only the teeth to be changed.
using CutRootsByGingivaResult = DentalContainer<MR::VertCoords>;

// The tuning of the fake gingiva each jaw's roots are cut by, whatever model the jaw shows.
using FakeGingivaParamsByJaw = std::map<JawType, FakeGingivaGeneratorParams>;

// Whether the jaw has a gingiva, fake or real, its roots are to stay under.
DENTALGEOMETRY_API bool hasGingivaToCutRootsUnder(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

// The configured fake gingiva tuning of each such jaw; main thread: a worker reads no setting.
DENTALGEOMETRY_API FakeGingivaParamsByJaw
collectFakeGingivaParamsToCutRootsBy( const std::shared_ptr<DataModel::JawPair>& jawPair );

// Reshape teeth roots of the jaws of @p fakeGingivaParams to stay under their fake gingiva on every stage.
// The crown and a protection zone past the marginline keep their shape, topology is never changed.
// The data model is not modified: the caller applies the returned points.
DENTALGEOMETRY_API MR::Expected<CutRootsByGingivaResult> computeTeethRootsCutByGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const CutRootsByGingivaParams& params,
    const FakeGingivaParamsByJaw& fakeGingivaParams, MR::ProgressCallback progressCallback = {} );

// The same for a single tooth against the given stages, empty result means that nothing protruded.
DENTALGEOMETRY_API std::optional<MR::VertCoords> cutToothRootByGingiva(
    const MR::Mesh& toothMesh, const MR::FaceBitSet& crownFaces, const std::vector<ToothStageGingiva>& stages,
    const CutRootsByGingivaParams& params );

} // namespace CaseExport
