#pragma once
#include "exports.h"

DENTALGEOMETRY_API MR::Vector3f mirrorPoint( const MR::Vector3f& point, const MR::Plane3f& plane );
DENTALGEOMETRY_API void mirrorTooth(
    const std::shared_ptr<DataModel::Tooth> from, std::shared_ptr<DataModel::Tooth> to, const MR::Plane3f& plane,
    const MR::AffineXf3f* fromXf = (MR::AffineXf3f*)nullptr );
DENTALGEOMETRY_API void mirrorTooth(
    const std::shared_ptr<DataModel::Tooth> from, std::shared_ptr<DataModel::Tooth> to,
    const MR::AffineXf3f* fromXf = (MR::AffineXf3f*)nullptr );
