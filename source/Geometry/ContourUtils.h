#pragma once
#include "exports.h"

#include "MRMesh/MRMeshFwd.h"

namespace ContourUtils
{

GEOMETRY_API void relaxContour( MR::Contour3f& contour, const int influence = 1 );
GEOMETRY_API MR::Contour3f getRelaxedContour( const MR::Contour3f& contour, const int influence = 1 );

GEOMETRY_API void projectContourOnMesh( MR::Contour3f& contour, const MR::Mesh& mesh );

GEOMETRY_API MR::Contour3f edgePathToContour( const MR::Mesh& mesh, const MR::EdgePath& edgePath );

GEOMETRY_API MR::Vector3f getCenterFromPoints( const MR::Contour3f& contour );
// The mean of the contour's points, its closing repeat of the first point counted once.
GEOMETRY_API MR::Vector3f getClosedContourCenter( const MR::Contour3f& contour );

} // namespace ContourUtils
