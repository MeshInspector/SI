#include "PointsWidgetConfiguration.h"

#include "MRViewer/MRPickPointManager.h"

#include "imgui.h"

void applyContoursWidgetLook( MR::PickPointManager& pickPointManager )
{
    const auto& config = MLHelpers::getConfig<ContoursWigetConfiguration, "technical.ContoursWidgetConfiguration">();
    MR::PickPointManager::Params& params = pickPointManager.params;
    params.surfacePointParams.radiusSizeType = config.pointsConfiguration.radiusSizeType;
    params.surfacePointParams.radius = config.pointsConfiguration.radius;
    params.ordinaryPointColor = MR::Color( config.ordinaryPointColor );
    params.lastPointColor = MR::Color( config.lastPointColor );
}

bool isAddPointKeyHeld()
{
    return !ImGui::GetIO().WantTextInput && ImGui::IsKeyDown( ImGuiKey_A );
}
