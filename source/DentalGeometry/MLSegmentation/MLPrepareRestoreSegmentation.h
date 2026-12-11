#pragma once

#include "DentalGeometry/exports.h"

#include "MRMesh/MRExpected.h"

#include <filesystem>

namespace DentalGeometry::MLSegmentation
{

struct AugmentationParams
{
    int phiCount = 3;
    int phiStepDeg = 5;
    int thetaSteps = 6;
};

DENTALGEOMETRY_API MR::Expected<void> prepareSegmentationImages(
    const std::shared_ptr<DataModel::JawPair>& jawPair, int resolution, int closeHops,
    const AugmentationParams& augmentation, const std::filesystem::path& outputFolder );

DENTALGEOMETRY_API MR::Expected<void> saveColorLegend( const std::filesystem::path& outputFolder );

DENTALGEOMETRY_API MR::Expected<void> restoreSegmentationFromImage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::filesystem::path& imagePath );

} // namespace DentalGeometry::MLSegmentation
