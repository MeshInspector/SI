#pragma once
#include "exports.h"

namespace HelpersUI
{

struct MeasurementForDraw
{
    std::shared_ptr<MR::VisualObject> obj;
    MR::PointOnObject pick;
    float distance = FLT_MAX;
};

// By mouse position and pre-calculated MR::VertScalars calculate a measurement [can be distance,thickness,. etc].
// Use case: preview measurements on a screen.
SMILEINSPECTORPLUGINS_API std::optional<MeasurementForDraw> getMeasurementForDraw(
    const std::unordered_map<const MR::ObjectMesh*, MR::VertScalars>& objectDistances );

// Draw label for given measurements near mouse position
SMILEINSPECTORPLUGINS_API bool drawUnderMouseMeasurement(
    MR::Viewer* viewer, const std::unordered_map<const MR::ObjectMesh*, MR::VertScalars>& objectDistances,
    std::string measurementName );

} // namespace HelpersUI
