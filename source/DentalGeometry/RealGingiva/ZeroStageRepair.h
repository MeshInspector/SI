#pragma once
#include "../exports.h"

#include "DataModel/RealGingivaParams.h"

#include "MRMesh/MRMesh.h"

namespace RealGingiva
{

// What the repair of the scan cut out and filled.
struct ScanRepair
{
    size_t tunnelFaceCount = 0; // faces cut through the tunnels
    size_t selfIntersectingFaceCount = 0; // self-intersecting faces, before the widening
    size_t removedFaceCount = 0; // faces cut out in all, those at the crown rings spared
    int filledHoleCount = 0; // holes inside the scan the cut left, filled
    int openHoleCount = 0; // holes reaching the scan's edge, left to the cut
};

// The tunnels and the self-intersections of `mesh` cut out and the holes inside it filled; no face at `keptVerts` goes.
[[nodiscard]] DENTALGEOMETRY_API ScanRepair
repairScan( MR::Mesh& mesh, const MR::VertBitSet& keptVerts, const DataModel::ScanRepairParams& params );

} // namespace RealGingiva
