#pragma once
#include "exports.h"

namespace DentalGeneration
{
struct ToothData;
}

namespace DentalUtils
{

// TODO move to Geometry ( if need ).
// Return biggest region on object where face normal of are correlated with given direction
DENTALGEOMETRY_API MR::FaceBitSet getMeshRegionWithCorrelatedNormals(
    const MR::Mesh& mesh, const MR::Vector3f& direction, float cosAngleLimit );

// Use getMeshRegionWithCorrelatedNormals to detect Tooth Incisal Edge FaceBitSet
DENTALGEOMETRY_API MR::FaceBitSet getToothOcclusalRegion(
    const std::shared_ptr<DataModel::Tooth> tooth, float cosAngleLimit );
DENTALGEOMETRY_API MR::FaceBitSet getToothOcclusalRegion(
    const DentalGeneration::ToothData& toothData, const MR::Vector3f& occlusal, float cosAngleLimit );
DENTALGEOMETRY_API MR::FaceBitSet getToothMesialRegion(
    const std::shared_ptr<DataModel::Tooth> tooth, float cosAngleLimit );
DENTALGEOMETRY_API MR::FaceBitSet getToothDistalRegion(
    const std::shared_ptr<DataModel::Tooth> tooth, float cosAngleLimit );
DENTALGEOMETRY_API MR::FaceBitSet getToothBuccalRegion(
    const std::shared_ptr<DataModel::Tooth> tooth, float cosAngleLimit );

} // namespace DentalUtils
