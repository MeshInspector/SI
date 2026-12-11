#pragma once

#include "exports.h"

namespace DataModel
{
class FillerData;
}

DENTALGEOMETRY_API MR::Mesh makeManualFillerMeshFromContours(
    const MR::Contour3f& contourA, const MR::AffineXf3f& xfA, const MR::Contour3f& contourB,
    const MR::AffineXf3f& xfB );
DENTALGEOMETRY_API MR::Mesh makeManualFillerMesh( const DataModel::FillerData& filler, const int stageIndex );

DENTALGEOMETRY_API MR::Mesh makeManualFillerMeshFromContours3(
    const MR::Contour3f& contourA, const MR::AffineXf3f& xfA, const MR::Contour3f& contourB, const MR::AffineXf3f& xfB,
    const MR::Contour3f& contourI, const MR::AffineXf3f& xfI );

// midpoint remains midpoint
DENTALGEOMETRY_API MR::AffineXf3f makeIntermediateContourXf(
    const MR::Vector3f& cA, const MR::AffineXf3f& xfA, const MR::Vector3f& cB, const MR::AffineXf3f& xfB );
