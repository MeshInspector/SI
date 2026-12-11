#pragma once

#include "OcclusogramUtils.h"

namespace ToothBoneDistance
{

enum class DistanceSource
{
    WholeTooth,
    RootOnly
};

// JSON sub-tree under "technical.Plugins.ToothBoneDistance.VisualModes".
struct VisualModesGroup
{
    HeatMap::PaletteVisualMode Smooth;
    HeatMap::PaletteVisualMode Sharp;
    MLHELPERS_REFLECTED(("Smooth", Smooth)("Sharp", Sharp))
};

// Full settings tree for the heat-map mode of "Root Protrusion Detection" plugin.
// Read once via loadSettings() instead of N getConfig<>() calls.
struct PluginSettings
{
    // Initial plugin mode at construction: "Protrusion" | "HeatMap".
    std::string DefaultMode;
    // Per-tooth distance source: "WholeTooth" | "RootOnly".
    std::string DistanceSource;
    // Heat-map upper bound buffer (mm) past the palette max value: AABB filter and findSignedDistances
    // upDistLimitSq both use paletteMaxValue + HeatMapMargin. Larger -> wider safety zone for tooth moves
    // between full rebuilds, but more bone verts touched per recompute.
    float HeatMapMargin;
    // Disable the plugin once all jaw bones are hidden.
    bool CloseWhenBonesHidden = true;
    // Master switch for the per-stage colour cache (multithread builds only).
    bool CacheEnabled = true;
    // Warm the active setup's cache on case/setup open, before the heat map is shown.
    bool PrewarmOnSetupChange = true;
    // Max distinct setups kept in the stage cache (LRU eviction); <= 0 means unlimited.
    int MaxCachedSetups = 3;
    // Draw the bone opaque while the heat map is shown (a translucent bone is depth-peeled: one draw per pass).
    bool OpaqueBone = false;
    // Depth-peeling passes while the heat map is shown; <= 0 keeps the viewer's own count.
    int DepthPeelPassesForHeatMapOnly = 3;
    // Period (s) of the render statistics log line while the heat map is shown; 0 keeps the log quiet.
    float RenderStatsLogPeriodSec = 0.f;
    // Legend window placement / look.
    MR::Color LabelsColor;
    MR::Color LabelsBackgroundColor;
    MR::Vector2f LegendWindowPos;
    MR::Vector2f LegendWindowSize;
    // Smooth / Sharp palette presets.
    VisualModesGroup VisualModes;

    MLHELPERS_REFLECTED(
        ("DefaultMode", DefaultMode)
        ("DistanceSource", DistanceSource)
        ("HeatMapMargin", HeatMapMargin)
        ("CloseWhenBonesHidden", CloseWhenBonesHidden)
        ("CacheEnabled", CacheEnabled)
        ("PrewarmOnSetupChange", PrewarmOnSetupChange)
        ("MaxCachedSetups", MaxCachedSetups)
        ("OpaqueBone", OpaqueBone)
        ("DepthPeelPassesForHeatMapOnly", DepthPeelPassesForHeatMapOnly)
        ("RenderStatsLogPeriodSec", RenderStatsLogPeriodSec)
        ("LabelsColor", LabelsColor)
        ("LabelsBackgroundColor", LabelsBackgroundColor)
        ("LegendWindowPos", LegendWindowPos)
        ("LegendWindowSize", LegendWindowSize)
        ("VisualModes", VisualModes) )
};

// Single read of the full "technical.Plugins.ToothBoneDistance" sub-tree.
PluginSettings loadSettings();

// Convert raw legend window pos/size from settings into a positioned, scaled ImVec2 pair.
HeatMap::Settings makeLegendWindowParams( const PluginSettings& settings );

// Parse the DistanceSource string from settings into the enum.
DistanceSource parseDistanceSource( const std::string& s );

} // namespace ToothBoneDistance
