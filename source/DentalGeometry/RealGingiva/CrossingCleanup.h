#pragma once
#include "../exports.h"

#include "CollarCleanup.h"

#include "DataModel/RealGingivaParams.h"

#include "MRMesh/MRFaceFace.h"
#include "MRMesh/MRMeshFwd.h"

#include <atomic>
#include <functional>

namespace RealGingiva
{

// What the passes of a crossing cleanup go by besides its tuning.
struct CrossingCleanupContext
{
    // the zero stage: an edge is stretched and a face turned against it, and its own crossings are left alone
    const MR::Mesh* referenceMesh = nullptr;
    const std::vector<MR::FaceFace>* referenceCrossings = nullptr;
    float crownEdgeLength = 0.f; // the longest edge inside the zero stage's patches, which a crown fill keeps to
    float collarEdgeLength = 0.f; // the mean edge of the deformable zone without the patches
    const MR::FaceBitSet* missingToothPatches = nullptr; // a thin strip touching them goes however long it is
    bool isRealTime = false; // logs at trace, measures no longest edge, may leave a cut open for debugging
    const std::atomic<bool>* cancelled = nullptr;
    std::string logName = "Real gingiva cleanup";
    // after each pass kept, with the mesh as it was before it on a later pass
    std::function<void( int pass, const CollarCleanup& cleanup, const MR::Mesh* meshBefore )> onPass;
};

// What crosses anew in `zone` cut out and filled pass after pass, the first also cutting stretched edges and spikes.
[[nodiscard]] DENTALGEOMETRY_API MR::Expected<void> cleanUpCrossings(
    MR::Mesh& mesh, DataModel::GingivaRegions& regions, MR::FaceBitSet& zone,
    const DataModel::DeformerParams::Cleanup& params, const CrossingCleanupContext& context );

// The crossings of the wall cut out and filled anew, marked as they were; the faces of the fill.
[[nodiscard]] DENTALGEOMETRY_API MR::Expected<MR::FaceBitSet> refillWallCrossings(
    MR::Mesh& mesh, DataModel::GingivaRegions& regions, const MR::FaceBitSet& zone,
    const DataModel::DeformerParams::Cleanup& params, const CrossingCleanupContext& context );

} // namespace RealGingiva
