#include "OcclusogramUtils.h"

#include "SmileInspectorPluginsUtils.h"

#include "MRMesh/MRSceneColors.h"
#include "MRViewer/MRPalette.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewport.h"

namespace
{

HeatMap::Settings sGetConfigSettings( const bool teethOcclusogram )
{
    HeatMap::Settings settings;
    if ( teethOcclusogram )
    {
        settings.labelsColor = MLHelpers::getConfig<MR::Color, "technical.Plugins.OcclusogramTeeth.LabelsColor">();
        settings.labelsBackgroundColor =
            MLHelpers::getConfig<MR::Color, "technical.Plugins.OcclusogramTeeth.LabelsBackgroundColor">();
        settings.legendWindowPos =
            MLHelpers::getConfig<MR::Vector2f, "technical.Plugins.OcclusogramTeeth.LegendWindowPos">();
        settings.legendWindowSize =
            MLHelpers::getConfig<MR::Vector2f, "technical.Plugins.OcclusogramTeeth.LegendWindowSize">();
    }
    else
    {
        settings.labelsColor = MLHelpers::getConfig<MR::Color, "technical.Plugins.OcclusogramJawScans.LabelsColor">();
        settings.labelsBackgroundColor =
            MLHelpers::getConfig<MR::Color, "technical.Plugins.OcclusogramJawScans.LabelsBackgroundColor">();
        settings.legendWindowPos =
            MLHelpers::getConfig<MR::Vector2f, "technical.Plugins.OcclusogramJawScans.LegendWindowPos">();
        settings.legendWindowSize =
            MLHelpers::getConfig<MR::Vector2f, "technical.Plugins.OcclusogramJawScans.LegendWindowSize">();
    }
    return settings;
}

} // namespace

namespace HeatMap
{

void drawLegend( MR::Palette& palette, const std::string& windowName, const Settings& settings )
{
    // the legend takes its label background from the viewport background, so that is swapped for the draw
    auto& viewport = MR::getViewerInstance().viewport();
    const auto originalBackground = viewport.getParameters().backgroundColor;
    const bool viewportNeedsRedraw = viewport.getRedrawFlag();
    viewport.setBackgroundColor( settings.labelsBackgroundColor );
    const auto originalLabelsColor = MR::SceneColors::get( MR::SceneColors::Labels );
    MR::SceneColors::set( MR::SceneColors::Labels, settings.labelsColor );
    palette.draw( windowName, settings.legendWindowPos, settings.legendWindowSize );
    MR::SceneColors::set( MR::SceneColors::Labels, originalLabelsColor );
    viewport.setBackgroundColor( originalBackground );
    // the swap raises the redraw flag after the frame sampled it, which re-renders the scene every other idle frame
    if ( !viewportNeedsRedraw )
        viewport.resetRedrawFlag();
}

Settings placeLegendWindow( const Settings& fromConfig )
{
    const float menuScaling = MR::UI::scale();

    const auto availRect = getMenuProperties().availableRect;
    const float x = availRect.min.x + fromConfig.legendWindowPos.x * menuScaling;
    const float y = availRect.min.y + fromConfig.legendWindowPos.y * menuScaling;
    const ImVec2 position( MR::ImGuiMV::GetMainViewportShift().x + x, MR::ImGuiMV::GetMainViewportShift().y + y );

    const auto height = std::min( std::max( 0.f, availRect.max.y - y ), fromConfig.legendWindowSize.y * menuScaling );
    const ImVec2 legendWindowSize = { fromConfig.legendWindowSize.x * menuScaling, height };

    Settings settings = fromConfig;
    settings.legendWindowSize = legendWindowSize;
    settings.legendWindowPos = position;
    return settings;
}

} // namespace HeatMap

namespace Occlusogram
{

std::map<HeatMap::Mode, HeatMap::PaletteVisualMode> getVisualModes( const bool teethOcclusogram )
{
    std::map<HeatMap::Mode, HeatMap::PaletteVisualMode> out;
    if ( teethOcclusogram )
    {
        out[HeatMap::Mode::Sharp] =
            MLHelpers::getConfig<HeatMap::PaletteVisualMode, "technical.Plugins.OcclusogramTeeth.VisualModes.Sharp">();
        out[HeatMap::Mode::Smooth] =
            MLHelpers::getConfig<HeatMap::PaletteVisualMode, "technical.Plugins.OcclusogramTeeth.VisualModes.Smooth">();
    }
    else
    {
        out[HeatMap::Mode::Sharp] = MLHelpers::getConfig<
            HeatMap::PaletteVisualMode, "technical.Plugins.OcclusogramJawScans.VisualModes.Sharp">();
        out[HeatMap::Mode::Smooth] = MLHelpers::getConfig<
            HeatMap::PaletteVisualMode, "technical.Plugins.OcclusogramJawScans.VisualModes.Smooth">();
    }
    return out;
}

HeatMap::Settings getLegendWindowParams( const bool teethOcclusogram )
{
    return HeatMap::placeLegendWindow( sGetConfigSettings( teethOcclusogram ) );
}

} // namespace Occlusogram
