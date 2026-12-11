#pragma once

#include "DentalGeometry/exports.h"

#include "Geometry/ReplaceRoot.h"

namespace DataModel
{
class CTTooth;
}

namespace CBCT
{
// params with the relax iterations meant for the origin of ctTooth: AI roots use the aiRoots* ones
DENTALGEOMETRY_API ReplaceRootsParam
paramsForCTTooth( const ReplaceRootsParam& params, const DataModel::CTTooth& ctTooth );

DENTALGEOMETRY_API bool replaceTeethRootsWithCtExtracted(
    bool improveConnectionSurfacePart, const ReplaceRootsParam& params );
} // namespace CBCT
