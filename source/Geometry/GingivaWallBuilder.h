#pragma once
#include "exports.h"

#include "LayerRingsSmoothing.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector3.h"

#include <vector>

namespace GingivaWallBuilder
{

struct WallParams
{
    int verticalResolution = 0; // rings appended between the boundary and the bottom ring
    int smoothingPasses = 0; // passes over the wall's interior rings once it stands
    LayerRingsSmoothing::Params ringSmoothing; // along each ring of a curved wall
    MLHELPERS_REFLECTED( ( verticalResolution )( smoothingPasses )( ringSmoothing ) )
};

struct WallResult
{
    MR::FaceBitSet wall;
    MR::FaceBitSet bottom;
    MR::UndirectedEdgeBitSet bottomBoundary;
};

// Ordered vertices of the mesh's only boundary loop; an error when it has none or more than one.
GEOMETRY_API MR::Expected<std::vector<MR::VertId>> getSingleBoundaryVertsOrdered( const MR::Mesh& mesh );

// The tangents a wall column leaves its top along and arrives at the bottom ring along, one per boundary vertex.
struct ColumnTangents
{
    std::vector<MR::Vector3f> top;
    std::vector<MR::Vector3f> bottom;
};

// Wall from the boundary to bottomRing, one point per boundary vertex, bottom closed; on error the mesh is untouched.
GEOMETRY_API MR::Expected<WallResult> appendWallToBottomRing(
    MR::Mesh& mesh, const std::vector<MR::VertId>& boundaryVerts, const std::vector<MR::Vector3f>& bottomRing,
    const WallParams& params, const ColumnTangents& columnTangents = {} );

} // namespace GingivaWallBuilder
