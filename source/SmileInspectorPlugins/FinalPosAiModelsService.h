#pragma once

#include "SmileInspectorCommonPlugins/SIUIElements.h"

#include "DataModelUtils/ml/FinalPosAiModels.h"

#include <string>
#include <vector>

// Selector of AI Final Position model: list fetched on first open, and model user selected
class FinalPosAiModelsService
{
public:
    // Empty when no specific model is chosen; the server picks its default.
    const std::string& selectedModelId() const { return selectedModelId_; }

    // Combo with the lazily-fetched models list; the fetch is triggered on first open.
    void drawSelector( float width );
private:
    void fetchAvailableModels_();

    std::vector<FinalPosAiModels::ModelInfo> models_;
    SI::UI::AsyncLoad load_;
    std::string selectedModelId_;
};
