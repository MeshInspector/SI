#pragma once
#include "exports.h"

#include "MRMesh/MRBox.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRProgressCallback.h"

namespace CBCT
{

struct DecimateBoneParams
{
    MR::Box3f teethBox; // all teeth of the jaw, in the coordinates of the bone mesh
    float importantMargin = 6.f; // mm the teeth box is expanded by on every side to make the important region
    int importantVertCount = 60000; // vertices kept in the important region, near the teeth
    int unimportantVertCount = 10000; // vertices kept in the rest of the bone, which is there only for the look
    MR::ProgressCallback progress;
};

struct DecimateBoneResult
{
    int importantVertsBefore = 0;
    int importantVertsAfter = 0;
    int unimportantVertsBefore = 0;
    int unimportantVertsAfter = 0;
    bool cancelled = false; // the progress callback stopped it; the mesh is left half done
};

// Two passes: the region near the teeth down to importantVertCount, then the rest down to unimportantVertCount.
GEOMETRY_API DecimateBoneResult decimateBone( MR::Mesh& boneMesh, const DecimateBoneParams& params );

} // namespace CBCT
