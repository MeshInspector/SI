#pragma once
#include "exports.h"

#include "MRMesh/MRMesh.h"

namespace TrimlineUtils
{

// Drops the key points a closed line turns sharper than minTurnAngleDeg at: at most maxDropped, never below three.
GEOMETRY_API void dropSharpTurns(
    std::vector<MR::VertId>& keyVerts, const MR::Mesh& mesh, const float minTurnAngleDeg, const size_t maxDropped );

// The same, but fixed points stay: a sharp turn at the end of a fixed run drops its loose neighbour; the dropped count.
GEOMETRY_API size_t dropSharpTurnsBesideFixed(
    std::vector<MR::VertId>& keyVerts, const MR::VertBitSet& fixedVerts, const MR::Mesh& mesh,
    const float minTurnAngleDeg, const size_t maxDropped );

GEOMETRY_API MR::SurfacePath getShortestPath(
    const MR::Mesh& mesh, const std::vector<MR::MeshTriPoint>& keyPoints, const MR::FaceBitSet& excludedFaces,
    bool closed = true );

// Goes through the vertex nearest to each key point.
GEOMETRY_API MR::EdgeLoop getShortestEdgePath(
    const MR::Mesh& mesh, const std::vector<MR::MeshTriPoint>& keyPoints, const float loopLenLim, bool closed = true );

GEOMETRY_API MR::EdgeLoop getShortestEdgePath(
    const MR::Mesh& mesh, const std::vector<MR::VertId>& keyVerts, const float loopLenLim, bool closed = true );

} // namespace TrimlineUtils
