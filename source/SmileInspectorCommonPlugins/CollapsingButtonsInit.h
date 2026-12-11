#pragma once

inline constexpr char GridToolsPluginName[] = "Grid Tools";
inline constexpr char DiagnosticToolsPluginName[] = "Diagnostics";
inline constexpr char MidPlanePluginName[] = "Midplane Tools";
inline constexpr char SplitViewPluginName[] = "Split View";

template <const char* PluginName>
class CollapsingButtonsWidget;

using GridToolsWidget = CollapsingButtonsWidget<GridToolsPluginName>;
using DiagnosticToolsWidget = CollapsingButtonsWidget<DiagnosticToolsPluginName>;
using MidPlaneWidget = CollapsingButtonsWidget<MidPlanePluginName>;
using SplitViewWidget = CollapsingButtonsWidget<SplitViewPluginName>;
