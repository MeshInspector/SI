#pragma once
#include "exports.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MREnums.h"
#include "MRMesh/MRMeshTopology.h"
#include "MRMesh/MRVector.h"

#include <memory>

namespace MR
{
class Laplacian;
} // namespace MR

namespace GeometryUtils
{

// Moves a region along with its boundary: its vertices take the harmonic interpolation of the displacement the boundary
// was given, so the region keeps its own shape. The same as positionVertsSmoothlySharpBd over the displacement, but the
// system is factorized once, on construction, and every apply() only solves it.
class DisplacementSmoother
{
public:
    // The region must not cover a whole connected component. The topology is copied: the solver refers to it.
    GEOMETRY_API DisplacementSmoother( const MR::MeshTopology& topology, const MR::VertBitSet& region );
    // The same over a topology shared with other smoothers of the mesh instead of a copy of its own.
    GEOMETRY_API DisplacementSmoother( std::shared_ptr<const MR::MeshTopology> topology, const MR::VertBitSet& region );
    // The same weighted by the cotangents of `restPoints` instead of one per edge, so that the layout follows the shape
    // rather than how densely it is triangulated.
    GEOMETRY_API DisplacementSmoother(
        const MR::MeshTopology& topology, const MR::VertBitSet& region, const MR::VertCoords& restPoints );
    GEOMETRY_API ~DisplacementSmoother();
    DisplacementSmoother( const DisplacementSmoother& ) = delete;
    DisplacementSmoother& operator=( const DisplacementSmoother& ) = delete;

    // `points` carry the moved boundary; the region's own vertices are set to `referencePoints` plus the interpolated
    // displacement. Thread-safe.
    GEOMETRY_API void apply( const MR::VertCoords& referencePoints, MR::VertCoords& points ) const;
private:
    void factorize_( const MR::VertBitSet& region, const MR::VertCoords& weightingPoints, MR::EdgeWeights edgeWeights );

    std::shared_ptr<const MR::MeshTopology> topology_;
    // stays empty: the solver is initialized from points of its own and never reads these afterwards
    MR::VertCoords unusedSolverPoints_;
    std::unique_ptr<MR::Laplacian> laplacian_;
    MR::VertBitSet boundaryVerts_;
};

} // namespace GeometryUtils
