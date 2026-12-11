#pragma once
#include "exports.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRVector3.h"

namespace LayerRingsSmoothing
{

struct Params
{
    int iterations = 0; // passes over each intermediate ring
    float factor = 0.f; // step towards the midpoint of the two neighbours per pass, in [0, 1]
    bool keepVolume = false; // cancels the drift towards the ring's centre; caps factor at 0.25
    MLHELPERS_REFLECTED( ( iterations )( factor )( keepVolume ) )
};

// Laplacian smoothing along each closed ring but the first and the last; pinned columns, if given, stay in place.
GEOMETRY_API void smoothLayerRings(
    std::vector<std::vector<MR::Vector3f>>& layerRings, const Params& params,
    const std::vector<bool>& pinnedColumns = {} );

} // namespace LayerRingsSmoothing
