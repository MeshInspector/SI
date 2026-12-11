#pragma once
#include "Utils/Reflection.h"

#include "MRViewer/MRSurfacePointPicker.h"

namespace MR
{
class PickPointManager;
} // namespace MR

struct PointsWidgetConfiguration
{
    MR::SurfacePointWidget::Parameters::PointSizeType radiusSizeType;
    float radius;
    MLHELPERS_REFLECTED((radiusSizeType)(radius))
};

struct ContoursWigetConfiguration
{
    PointsWidgetConfiguration pointsConfiguration;
    MR::Vector3f ordinaryPointColor;
    MR::Vector3f lastPointColor;
    MLHELPERS_REFLECTED((pointsConfiguration)
                        (ordinaryPointColor)
                        (lastPointColor)
    )
};

// Look of the interpolated contour: the line itself, the spline sample points on it and the normals
struct ContourInterpolationVisualsConfiguration
{
    MR::Color lineColor;
    float lineWidth;
    MR::Color pointColor;
    float pointSize;
    MR::Color normalsColor;
    float normalsWidth;
    MLHELPERS_REFLECTED((lineColor) (lineWidth)
                        (pointColor) (pointSize)
                        (normalsColor) (normalsWidth)
    )
};

// Point size and colours of technical.ContoursWidgetConfiguration.
void applyContoursWidgetLook( MR::PickPointManager& pickPointManager );

// Whether A, the key a click adds a point to a contour with, is held, and not taken by a text field being typed in.
bool isAddPointKeyHeld();
