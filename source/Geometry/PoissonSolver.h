#pragma once
#include "exports.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRId.h"
#include "MRMesh/MRMeshFwd.h"

#include <memory>

namespace GeometryUtils
{

// Solves a weighted laplacian for the free vertices of a mesh while the rest are held: for every free vertex v, the
// weighted sum over its edges of ( p_v - p_neighbour ) equals a right-hand side the caller gives. The system is
// factorized once, in prepare(), so every solve() only substitutes back.
class PoissonSolver
{
public:
    GEOMETRY_API PoissonSolver();
    GEOMETRY_API ~PoissonSolver();
    PoissonSolver( const PoissonSolver& ) = delete;
    PoissonSolver& operator=( const PoissonSolver& ) = delete;

    // Every edge of a free vertex needs a positive weight and every connected piece of free vertices a held neighbour,
    // or the system is singular and an error comes back.
    [[nodiscard]] GEOMETRY_API MR::Expected<void> prepare(
        const MR::MeshTopology& topology, const MR::VertBitSet& freeVerts,
        const MR::UndirectedEdgeScalars& edgeWeights );

    // `rightHandSides` hold one value per free vertex, in the order of their ids. The held neighbours are read from
    // `points`, and the free vertices are written there. Thread-safe.
    GEOMETRY_API void solve( const std::vector<MR::Vector3f>& rightHandSides, MR::VertCoords& points ) const;
private:
    struct Factorization;
    std::unique_ptr<Factorization> factorization_;
    std::vector<MR::VertId> freeVertList_;
    // an edge from a free vertex to a held one, whose side moves to the right-hand side of the free vertex
    struct HeldNeighbourEdge
    {
        int freeIndex = 0;
        MR::VertId heldVert;
        float weight = 0.f;
    };
    std::vector<HeldNeighbourEdge> heldNeighbourEdges_;
};

} // namespace GeometryUtils
