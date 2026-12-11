#pragma once

#include "exports.h"

#include "Geometry/PartialOffsetHealing.h"

#include "MRMesh/MRMeshBoolean.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshFillHole.h"

namespace DataModel
{
struct PrintableModelRegions;
} // namespace DataModel

namespace DentalBoolean
{

struct BooleanProblemFaces
{
    MR::FaceBitSet problemA;
    MR::FaceBitSet problemB;
};

struct HealBadRegionWithCutAndFillParams
{
    int expandHops = 2;
    bool useDelRegionKeepBd = true;
    bool keepLoneHoles = false;
    bool keepOnlyLargestComponent = true;
    float dropCutOffPiecesBelow = 0.1f; // share of the largest piece of their component; 0 keeps all pieces
    bool fillAllHoles = true;

    MR::MeshComponents::FaceIncidence largestComponentIncidence = MR::MeshComponents::FaceIncidence::PerEdge;
    float largestComponentMinArea = 0.0f;

    MR::FillHoleParams fillHoleParams;

    MLHELPERS_REFLECTED ((expandHops)(useDelRegionKeepBd)(keepLoneHoles)(keepOnlyLargestComponent)(dropCutOffPiecesBelow)(fillAllHoles)(largestComponentMinArea))
};

struct HealBadRegionWithCutAndFillResult
{
    MR::FaceBitSet inputRegion;
    MR::FaceBitSet expandedRegion;
    MR::FaceBitSet removedRegion;
    MR::FaceBitSet largestComponentRegion;
    int numFilledHoles = 0;
};

// Cuts the problem region widened by expandHops out of the mesh and fills the holes; a piece with a kept vertex stays.
DENTALGEOMETRY_API HealBadRegionWithCutAndFillResult healBadRegionWithCutAndFill(
    MR::Mesh& mesh, const MR::FaceBitSet& problemRegion, const HealBadRegionWithCutAndFillParams& params,
    const MR::VertBitSet* keptVerts = nullptr );

DENTALGEOMETRY_API BooleanProblemFaces getBooleanProblemFaces(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::BooleanResult& br, const MR::AffineXf3f* rigidB2A,
    bool includeSelfIntersections, MR::ProgressCallback cb = {} );

// Each input's faces within `radius` of the other's vertices in an inside-out pocket of it, and the folds they touch.
DENTALGEOMETRY_API BooleanProblemFaces
getInsideOutPocketFaces( const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::AffineXf3f* rigidB2A, float radius );

// Each input's self-intersecting faces within `distance` of the other input.
DENTALGEOMETRY_API BooleanProblemFaces getSelfIntersectionsNearOtherInput(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::AffineXf3f* rigidB2A, float distance );

// Each input's faces along a closed intersection contour less than `maxExtent` across, where the inputs barely touch.
DENTALGEOMETRY_API BooleanProblemFaces getFacesAlongSmallContours(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::AffineXf3f* rigidB2A, float maxExtent );

enum class MeshHealingMethod
{
    CutAndFill,
    PartialOffset // cut and filled first; from the second iteration swallowed by a cover, CutAndFill where that fails
};

struct MeshHealingParams
{
    MeshHealingMethod method = MeshHealingMethod::CutAndFill;
    HealBadRegionWithCutAndFillParams cutAndFillParams;
    PartialOffsetHealing::Params partialOffsetParams;
    MLHELPERS_REFLECTED((method)(cutAndFillParams)(partialOffsetParams))
};

struct DentalBooleanWithMeshHealingParams
{
    int maxHealingIterations = 3;
    int expandHopsStep = 1;
    bool includeSelfIntersections = true;
    bool stopIfNoProblemsDetected = true;
    float insideOutPocketRadius = 0.3f; // mm cut around a vertex in an inside-out pocket of the other input; 0 off
    float nearSelfIntersectionDistance = 0.5f; // mm; self-intersections this near the other input are healed next
    float smallContourExtent = 0.3f; // mm; faces along a smaller closed contour are healed last; 0 off

    // If true, after exhausting heal attempts on a Union operation, fall back to fakeBooleanAsAddPart
    // which appends meshB as a separate connected component. Non-Union operations ignore this flag.
    // The function returns a valid BooleanResult with errorString cleared; a `warn` is logged.
    bool useFakeBooleanAsAddPartOnFailure = true;

    MeshHealingParams meshHealing;
    MLHELPERS_REFLECTED((maxHealingIterations)(expandHopsStep)(includeSelfIntersections)(stopIfNoProblemsDetected)(insideOutPocketRadius)(nearSelfIntersectionDistance)(smallContourExtent)(useFakeBooleanAsAddPartOnFailure)(meshHealing))
};

struct MeshHealingIterationInfo
{
    bool healedA = false;
    bool healedB = false;

    MR::FaceBitSet problemA;
    MR::FaceBitSet problemB;

    int appliedExpandHopsA = 0;
    int appliedExpandHopsB = 0;
};

struct DentalBooleanWithMeshHealingDebugInfo
{
    int numBooleanCalls = 0;
    int numHealingIterations = 0;
    std::vector<MeshHealingIterationInfo> iterations;
};

// Runs once when the boolean succeeds on a healed input: (input, healed input, healed faces to input faces).
using MeshHealedCallback =
    std::function<void( const MR::Mesh& oldMesh, const MR::Mesh& newMesh, const MR::FaceMap& newToOldFaces )>;
// A callback that carries every region of `regions` onto the healed input; `regions` must outlive it.
[[nodiscard]] DENTALGEOMETRY_API MeshHealedCallback followHealing( DataModel::PrintableModelRegions& regions );
// A callback that carries `faces` onto the healed input; `faces` must outlive it.
[[nodiscard]] DENTALGEOMETRY_API MeshHealedCallback followHealing( MR::FaceBitSet& faces );
// MR::boolean healing its inputs; the mapper is of the healed input where its callback is given, else of the input.
DENTALGEOMETRY_API MR::BooleanResult dentalBooleanWithMeshHealing(
    const MR::Mesh& meshA, const MR::Mesh& meshB, MR::BooleanOperation operation,
    const MR::AffineXf3f* rigidB2A = nullptr, MR::BooleanResultMapper* mapper = nullptr, MR::ProgressCallback cb = {},
    const DentalBooleanWithMeshHealingParams& params = {}, DentalBooleanWithMeshHealingDebugInfo* debugInfo = nullptr,
    const MeshHealedCallback& onMeshAHealed = {}, const MeshHealedCallback& onMeshBHealed = {},
    const MR::FaceBitSet* keptFacesOfA = nullptr );

// Union-only "best-effort" fallback when the real boolean cannot be performed on meshA and meshB.
// meshA is left untouched; meshB (optionally transformed by rigidB2A) is appended via
// MR::Mesh::addMesh as a separate connected component — new faces land strictly at the tail of the
// face list. Overlap geometry between A and B is NOT resolved.
//
// If a BooleanResultMapper is supplied, its A-map is set to identity and its B-map is populated with
// the exact from-B -> result face, vertex and edge maps returned by addMesh.
//
// Intended to be called from dentalBooleanWithMeshHealing as a last resort, but is usable
// standalone.
DENTALGEOMETRY_API MR::Expected<MR::Mesh> fakeBooleanAsAddPart(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::AffineXf3f* rigidB2A = nullptr,
    MR::BooleanResultMapper* mapper = nullptr );

} // namespace DentalBoolean
