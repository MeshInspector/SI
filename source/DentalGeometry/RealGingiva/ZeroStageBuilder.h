#pragma once
#include "../exports.h"

#include "BlackTriangleSaddle.h"
#include "CrownPatches.h"
#include "InitialTrimline.h"
#include "ZeroStageWall.h"

#include "DataModel/DentalContainer.h"
#include "DataModel/GingivaBasis.h"
#include "DataModel/JawType.h"
#include "DataModel/ZeroStageGingiva.h"

#include "Geometry/ArchPointOrdering.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRProgressCallback.h"

#include <memory>

class IArchForm;

namespace DataModel
{
class JawPair;
} // namespace DataModel

namespace DentalUtils
{
struct GingivaGeneratorParams;
} // namespace DentalUtils

namespace RealGingiva
{

using DataModel::BridgeParams;
using DataModel::ScanCleanupParams;
using DataModel::SpikeRemovalParams;
using DataModel::TerminalSeamParams;
using DataModel::ZeroStageParams;

struct ZeroStageInput
{
    // The gingiva scan the cutting line was laid out on.
    const MR::Mesh& gingivaScanMesh;
    // The ring each crown left in that scan.
    const DentalContainer<MR::VertBitSet>& marginVerts;
    // Closed cutting line, given as vertices of that scan in loop order.
    const std::vector<MR::VertId>& trimlineKeyVerts;
    const DataModel::GingivaBasis& basis;
    // Crown border of each tooth in its own coordinates, and what places it where the scan has it.
    const DentalContainer<MR::Contour3f>& toothMargins;
    const DentalContainer<MR::AffineXf3f>& toothXfs;
    // Orders the teeth for the base ring as the fake gingiva orders them; without it they go by their numbers.
    const IArchForm* arch = nullptr;
    ArchPointOrdering toothOrdering = ArchPointOrdering::ByToothIndex;
    // The fake gingiva of the jaw: its base ring, the plane that ring lies in, and the wall's profile at the margins.
    const DentalUtils::GingivaGeneratorParams& fakeGingivaParams;
    const ZeroStageParams& params;
    // The scan behind these teeth is dropped and built anew along the cap; empty keeps the scan as it is.
    const std::vector<TerminalCap>& terminalCaps;
    // Each tooth in its own coordinates, placed by toothXfs; the saddles keep clear of them, none lays them straight.
    const DentalContainer<const MR::Mesh*>* toothMeshes = nullptr;
    // The deformers' cleanup, cutting out every crossing of the zero stage, the scan's own folds too.
    DataModel::DeformerParams::Cleanup crossingCleanup;
    MR::ProgressCallback progress;
};

struct ZeroStageResult
{
    MR::Mesh mesh;
    DataModel::RealGingivaMarkup markup;
    MR::VertBitSet wallSeeds; // the margin and bridge vertices the wall was stood with
    float automaticBaseShift = 0.f; // mm the base went lingually beyond the jaw's own shift
    DataModel::BaseRingLayout baseRing; // the ring the wall stands on, for the stages to lay out again
};

// The gingiva the deformers start from: the cut scan with the crown holes closed and a wall down to the base ring.
DENTALGEOMETRY_API MR::Expected<ZeroStageResult> buildZeroStageGingiva( const ZeroStageInput& input );

// The same for a jaw of the case along the given line: its teeth where stage 0 has them, its arch and its fake gingiva.
DENTALGEOMETRY_API MR::Expected<DataModel::RealGingivaGeometry> buildZeroStageGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const InitialTrimline& trimline,
    const ZeroStageParams& params, const MR::ProgressCallback& progress = {} );

// The jaw has a gingiva scan, and its case type is not one made with the fixed trim line, which has no gingiva to swap.
[[nodiscard]] DENTALGEOMETRY_API bool canBuildZeroStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

// Wall and base stood again, the scan cut below the new base; empty wallSeeds come from the crown patches.
DENTALGEOMETRY_API MR::Expected<ZeroStageResult> rebuildZeroStageWall(
    MR::Mesh zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const MR::VertBitSet& wallSeeds,
    const ZeroStageWallInput& wallInput, const DataModel::GingivaBasis& basis, int interproximalOverlapHops,
    float socketRadius );

// The same for the jaw's zero stage, standing on the jaw's current gingiva base, with the params it was built with.
DENTALGEOMETRY_API MR::Expected<DataModel::RealGingivaGeometry> rebuildZeroStageWall(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

using DataModel::loadZeroStageParams;

// The jaw's zero stage knows the cutting line it was built along, and the line saved on the scan is another one.
[[nodiscard]] DENTALGEOMETRY_API bool isBuiltAlongAnotherLine(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

// The jaw can get a real gingiva but has none built, or one built along another line: the work of the Real Gingiva
// step.
[[nodiscard]] DENTALGEOMETRY_API bool needsZeroStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

} // namespace RealGingiva
