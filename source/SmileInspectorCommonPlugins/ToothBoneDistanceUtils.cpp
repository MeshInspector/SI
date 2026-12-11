#include "ToothBoneDistanceUtils.h"

#include "SmileInspectorPluginsUtils.h"

namespace ToothBoneDistance
{

PluginSettings loadSettings()
{
    return MLHelpers::getConfig<PluginSettings, "technical.Plugins.ToothBoneDistance">();
}

HeatMap::Settings makeLegendWindowParams( const PluginSettings& settings )
{
    const float menuScaling = MR::UI::scale();

    const auto availRect = getMenuProperties().availableRect;
    const float x = availRect.min.x + settings.LegendWindowPos.x * menuScaling;
    const float y = availRect.min.y + settings.LegendWindowPos.y * menuScaling;
    const ImVec2 position( MR::ImGuiMV::GetMainViewportShift().x + x, MR::ImGuiMV::GetMainViewportShift().y + y );

    const auto height = std::min( std::max( 0.f, availRect.max.y - y ), settings.LegendWindowSize.y * menuScaling );
    const ImVec2 windowSize = { settings.LegendWindowSize.x * menuScaling, height };

    HeatMap::Settings out;
    out.labelsColor = settings.LabelsColor;
    out.labelsBackgroundColor = settings.LabelsBackgroundColor;
    out.legendWindowPos = position;
    out.legendWindowSize = windowSize;
    return out;
}

DistanceSource parseDistanceSource( const std::string& s )
{
    if ( s == "RootOnly" )
        return DistanceSource::RootOnly;
    return DistanceSource::WholeTooth;
}

} // namespace ToothBoneDistance
