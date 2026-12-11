#pragma once

#include "exports.h"

namespace MR
{
class Palette;
}

// Shared palette/legend types for surface heat-map style visualizations
// (Occlusogram, Tooth-Bone Distance, etc.). Per-feature config sits in
// the matching JSON branch under technical.Plugins.*.
namespace HeatMap
{

struct PaletteSetup
{
    int discretization;
    std::string filter;
    std::vector<MR::Color> colors;
    MLHELPERS_REFLECTED(("Discretization", discretization)("Filter", filter)("Colors", colors))
};

struct PaletteVisualMode
{
    std::map<float, float> points;
    int labelsDiscretization;
    PaletteSetup paletteSetup;
    MLHELPERS_REFLECTED(("Points", points)("PaletteSetup", paletteSetup)("LabelsDiscretization", labelsDiscretization))
};

enum class Mode
{
    Smooth,
    Sharp
};

struct Settings
{
    MR::Color labelsColor;
    MR::Color labelsBackgroundColor;
    MR::Vector2f legendWindowPos;
    MR::Vector2f legendWindowSize;
};

// Draws the palette legend window with the label colours of the settings, leaving the scene's redraw state as it was.
COREPLUGINS_API void drawLegend( MR::Palette& palette, const std::string& windowName, const Settings& settings );

// The legend window as drawLegend takes it, from the position and the size a config gives in unscaled px from
// the top-left of the free area: scaled, placed on the screen, its height cut to what is left below
COREPLUGINS_API Settings placeLegendWindow( const Settings& fromConfig );

} // namespace HeatMap

namespace Occlusogram
{

std::map<HeatMap::Mode, HeatMap::PaletteVisualMode> getVisualModes( const bool teethOcclusogram );

HeatMap::Settings getLegendWindowParams( const bool teethOcclusal );

} // namespace Occlusogram
