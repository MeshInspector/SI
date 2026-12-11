#pragma once

#include "Geometry/exports.h"

#include "MRMesh/MRColor.h"
#include "MRMesh/MRImage.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRVector.h"
#include "MRMesh/MRVector2.h"

#include <vector>

namespace Geometry::MLSegmentation::Learning
{

GEOMETRY_API MR::Image renderLabelImage(
    const MR::Vector<MR::FaceId, MR::PixelId>& pixelFaces, const std::vector<MR::FaceBitSet>& regions,
    const std::vector<MR::Color>& regionColors, const MR::Vector2i& resolution,
    MR::Color background = MR::Color::black() );

} // namespace Geometry::MLSegmentation::Learning
