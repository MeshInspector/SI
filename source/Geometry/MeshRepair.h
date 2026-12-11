#pragma once

#include "exports.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMeshFwd.h"

// Issues of mesh that keep it from printing: each kind counted, then fixed, by MeshLib's algorithms
namespace MeshRepair
{

// which try of repeated repair fixes
struct RepairTry
{
    bool first = false;
    bool last = false;
};

// components of less than 0.2% of mesh area
GEOMETRY_API MR::Expected<int> countSmallComponents( const MR::Mesh& mesh, const MR::ProgressCallback& progress );
GEOMETRY_API MR::Expected<void> removeSmallComponents( MR::Mesh& mesh, const MR::ProgressCallback& progress );

// holes of perimeter up to third of box diagonal
GEOMETRY_API MR::Expected<int> countSmallHoles( const MR::Mesh& mesh, const MR::ProgressCallback& progress );

// components of faces oriented against their neighbours
GEOMETRY_API MR::Expected<int> countDisorientedComponents( const MR::Mesh& mesh, const MR::ProgressCallback& progress );
GEOMETRY_API MR::Expected<void> fixDisorientations( MR::Mesh& mesh, const MR::ProgressCallback& progress );

// faces of tunnels surrounded by loop up to 10 * tolerance
GEOMETRY_API MR::Expected<int> countSmallTunnelFaces(
    const MR::Mesh& mesh, const float tolerance, const MR::ProgressCallback& progress );
GEOMETRY_API MR::Expected<void> fillSmallTunnels(
    MR::Mesh& mesh, const float tolerance, const MR::ProgressCallback& progress );

// self-intersecting faces, touching ones included
GEOMETRY_API MR::Expected<int> countSelfIntersectingFaces( const MR::Mesh& mesh, const MR::ProgressCallback& progress );
GEOMETRY_API MR::Expected<void> fixSelfIntersections(
    MR::Mesh& mesh, const RepairTry repairTry, const MR::ProgressCallback& progress );

// degeneracies: faces of aspect ratio over 1e3, multiple edges, edges shorter than 0.01 * tolerance
GEOMETRY_API MR::Expected<int> countDegenerateFaces( const MR::Mesh& mesh, const MR::ProgressCallback& progress );
GEOMETRY_API MR::Expected<int> countMultipleEdges( const MR::Mesh& mesh, const MR::ProgressCallback& progress );
GEOMETRY_API MR::Expected<int> countShortEdges(
    const MR::Mesh& mesh, const float tolerance, const MR::ProgressCallback& progress );
GEOMETRY_API MR::Expected<void> fixDegeneracies(
    MR::Mesh& mesh, const float tolerance, const RepairTry repairTry, const MR::ProgressCallback& progress );

} // namespace MeshRepair
