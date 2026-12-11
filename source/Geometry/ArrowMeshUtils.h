#pragma once

#include "exports.h"

#include "MRMesh/MRMeshFwd.h"

namespace ArrowMeshUtils
{

GEOMETRY_API MR::Mesh makeArrowMesh(
    const MR::Vector3f& center, const MR::Vector3f& position, const float radius, const float length );
GEOMETRY_API MR::Mesh makeLineMesh(
    const MR::Vector3f& center, const MR::Vector3f& position, const float radius, const int resolution = 64 );

GEOMETRY_API MR::Mesh makeActiveArrowMesh(
    const MR::Vector3f& center, const MR::Vector3f& position, const float arrowRadius, const float length,
    const float radius, const bool doubleSide );

GEOMETRY_API MR::Mesh makeTorusSectorMesh(
    const float primaryRadius, const float secondaryRadius, float sector, const int primaryResolution = 512,
    const int secondaryResolution = 32 );

GEOMETRY_API MR::Mesh makeRotationArrowMesh(
    const float primaryRadius, const float secondaryRadius, const float sector, const float emptySector,
    const bool withArrow, const float arrowRadius, const float arrowLength );

GEOMETRY_API MR::Mesh makeSausageMesh( const float primaryRadius, const float secondaryRadius, float sector );

GEOMETRY_API MR::Mesh makeActiveSausageMesh(
    const float primaryRadius, const float secondaryRadius, const float sector, const float helperRadius,
    const float helperSector, const bool withArrows, const float arrowRadius, const float arrowLength,
    const bool doubleSide, const float rotateRad );

GEOMETRY_API MR::Mesh makeActiveHoverMesh(
    const float primaryRadius, const float secondaryRadius, const float sector, const bool doubleSide,
    const float rotateRad );

} // namespace ArrowMeshUtils
