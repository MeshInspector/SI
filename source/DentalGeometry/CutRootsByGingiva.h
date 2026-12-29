#pragma once

#include "exports.h"

#include "DataModel/DentalContainer.h"
#include "DataModel/JawPair.h"

#include "Geometry/FixSelfIntersections.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRProgressCallback.h"

#include <optional>
#include <vector>

namespace DataModel
{
class Gingiva;
} // namespace DataModel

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

// The gingiva of the model the jaw is set to that roots are cut by: a fake one, or a real one with its zero stage.
DENTALGEOMETRY_API std::shared_ptr<DataModel::Gingiva> findGingivaToCutRootsBy(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

// Reshape teeth roots to stay under the gingiva on every stage they are presented on.
// The crown and a protection zone past the marginline keep their shape, topology is never changed.
// The data model is not modified: the caller applies the returned points.
DENTALGEOMETRY_API MR::Expected<CutRootsByGingivaResult> computeTeethRootsCutByGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const CutRootsByGingivaParams& params,
    MR::ProgressCallback progressCallback = {} );

// The same for a single tooth against the given stages, empty result means that nothing protruded.
DENTALGEOMETRY_API std::optional<MR::VertCoords> cutToothRootByGingiva(
    const MR::Mesh& toothMesh, const MR::FaceBitSet& crownFaces, const std::vector<ToothStageGingiva>& stages,
    const CutRootsByGingivaParams& params );

} // namespace CaseExport
