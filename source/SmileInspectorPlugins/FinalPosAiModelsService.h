#pragma once

#include "SmileInspectorCommonPlugins/SIUIElements.h"

#include <functional>
#include <string>
#include <vector>

// Owns the AI Final Position models: async /models fetch, response cache, and the user-selected model id.
class FinalPosAiModelsService
{
public:
    struct ModelInfo
    {
        std::string modelId;
        std::string name;
        std::string description;
        bool deprecated = false;
        bool isDefault = false;
    };

    // Empty when no specific model is chosen; the server picks its default.
    const std::string& selectedModelId() const { return selectedModelId_; }

    // Combo with the lazily-fetched models list; the fetch is triggered on first open.
    void drawSelector( float width );

    // Headless async fetch (same /models endpoint+auth as the UI selector, but independent of load_/models_).
    // Exactly one callback fires, on the main thread. For batch tooling that has no UI.
    void fetchModels(
        std::function<void( const std::vector<ModelInfo>& )> onDone,
        std::function<void( const std::string& )> onError ) const;
private:
    void fetchAvailableModels_();

    std::vector<ModelInfo> models_;
    SI::UI::AsyncLoad load_;
    std::string selectedModelId_;
};
