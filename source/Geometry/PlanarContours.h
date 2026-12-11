#pragma once
#include "exports.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRMeshFwd.h"

#include <cfloat>

namespace PlanarContours
{

struct RelaxCrossingsParams
{
    float safeAngleDeg = FLT_MAX; // a window with a vertex turning sharper than this moves only such vertices first
    int minRadius = 0; // vertices on each side of a crossing edge moved at first
    int maxRadius = 0; // the window grows up to this many vertices on each side
    int iterations = 0; // passes per window size
    float maxShiftInWalls = FLT_MAX; // a vertex moves at most this part of the thinnest wall

    MLHELPERS_REFLECTED(("SafeAngleDeg", safeAngleDeg)
        ("MinRadius", minRadius)
        ("MaxRadius", maxRadius)
        ("Iterations", iterations)
        ("MaxShiftInWalls", maxShiftInWalls))
};

// unties crossing cut contours in their plane, moving only vertices with all faces in movableFaces; false: mesh as was
GEOMETRY_API bool relaxCutContourCrossings(
    MR::Mesh& mesh, const std::vector<MR::EdgeLoop>& cutContours, const MR::FaceBitSet& movableFaces,
    const MR::Vector3f& planeNormal, float thinnestWall, const RelaxCrossingsParams& params );

} // namespace PlanarContours
