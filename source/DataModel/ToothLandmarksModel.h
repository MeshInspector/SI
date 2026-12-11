#pragma once
#include "exports.h"

#include "ToothLandmarkTypes.h"

#include "MRMesh/MRVector3.h"

namespace DataModel
{

class LandmarksModel final
{
public:
    DATAMODEL_API LandmarksModel();

    DATAMODEL_API const std::unordered_map<ToothLandmarkAxis, std::optional<MR::Vector3f>>& axes() const noexcept;
    DATAMODEL_API const std::unordered_map<ToothLandmarkPoint, std::optional<MR::Vector3f>>& points() const noexcept;

    DATAMODEL_API void setAxis( const ToothLandmarkAxis a, const MR::Vector3f& newAxis ) noexcept;
    DATAMODEL_API std::optional<MR::Vector3f> getAxis( const ToothLandmarkAxis a ) const noexcept;

    DATAMODEL_API void setPoint( const ToothLandmarkPoint p, const MR::Vector3f& newPoint ) noexcept;
    DATAMODEL_API std::optional<MR::Vector3f> getPoint( const ToothLandmarkPoint p ) const noexcept;

    DATAMODEL_API void clear() noexcept;
private:
    std::unordered_map<ToothLandmarkAxis, std::optional<MR::Vector3f>> axes_;
    std::unordered_map<ToothLandmarkPoint, std::optional<MR::Vector3f>> points_;
};

} // namespace DataModel
