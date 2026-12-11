#pragma once
#include "../exports.h"

#include "DataModel/BaseRingLayout.h"
#include "DataModel/DentalContainer.h"
#include "DataModel/RealGingivaParams.h"

#include "Geometry/ArchPointOrdering.h"
#include "Geometry/GingivaWallBuilder.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMeshFwd.h"

class IArchForm;

namespace DentalUtils
{
struct GingivaGeneratorParams;
} // namespace DentalUtils

namespace RealGingiva
{

using DataModel::WallRootClearanceParams;
using DataModel::WallShapeParams;

// What the wall takes of the jaw: the teeth that order its base ring and the fake gingiva it descends to.
struct ZeroStageWallInput
{
    const DentalContainer<MR::Contour3f>& toothMargins;
    const DentalContainer<MR::AffineXf3f>& toothXfs;
    const IArchForm* arch = nullptr;
    ArchPointOrdering toothOrdering = ArchPointOrdering::ByToothIndex;
    const DentalUtils::GingivaGeneratorParams& fakeGingivaParams;
    const WallShapeParams& params;
    // Each tooth in its own frame, placed by toothXfs; with them the wall is kept off the roots.
    const DentalContainer<const MR::Mesh*>* toothMeshes = nullptr;
    // mm the base goes lingually past the jaw's own shift; none fits it to the cut
    std::optional<float> automaticBaseShift;
};

struct StoodWall
{
    GingivaWallBuilder::WallResult wall;
    float automaticBaseShift = 0.f; // mm the base went lingually beyond the jaw's own shift
    DataModel::BaseRingLayout baseRing; // the ring the wall stands on, with that shift
};

// The plane the fake gingiva's base ring lies in, its normal pointing to the teeth.
[[nodiscard]] DENTALGEOMETRY_API MR::Plane3f makeBasePlane(
    const DentalUtils::GingivaGeneratorParams& fakeGingivaParams );

// The wall from the mesh's only boundary down to the fake gingiva's base ring, leaving the margins as the fake one.
[[nodiscard]] DENTALGEOMETRY_API MR::Expected<StoodWall> standWall(
    MR::Mesh& mesh, const MR::VertBitSet& marginSeeds, const ZeroStageWallInput& input );

} // namespace RealGingiva
