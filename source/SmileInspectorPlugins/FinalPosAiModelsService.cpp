#include "FinalPosAiModelsService.h"

#include "SmileInspectorCommonPlugins/UIUtils.h"

#include <fmt/format.h>

void FinalPosAiModelsService::drawSelector( float width )
{
    std::string preview = s_tr( "Default" );
    if ( !selectedModelId_.empty() )
    {
        preview = selectedModelId_;
        for ( const auto& m : models_ )
        {
            if ( m.modelId == selectedModelId_ )
            {
                preview = m.name;
                break;
            }
        }
    }

    ImGui::SetNextItemWidth( width );
    SI::UI::comboAsyncLoad(
        "##FinalPosAiModel", preview, load_, [this] { fetchAvailableModels_(); },
        [this]
        {
            const bool defaultSelected = selectedModelId_.empty();
            if ( ImGuiHelpers::selectable( s_tr( "Default" ).c_str(), defaultSelected ) )
                selectedModelId_.clear();
            if ( defaultSelected )
                ImGui::SetItemDefaultFocus();

            for ( const auto& m : models_ )
            {
                std::string label = m.name;
                if ( m.isDefault )
                    label += s_tr( " (default)" );
                if ( m.deprecated )
                    label += s_tr( " [deprecated]" );
                const bool selected = ( selectedModelId_ == m.modelId );
                if ( ImGuiHelpers::selectable( ( label + "##" + m.modelId ).c_str(), selected ) )
                    selectedModelId_ = m.modelId;
                if ( !m.description.empty() )
                    ImGuiHelpers::setTooltipIfHovered( m.description.c_str() );
                if ( selected )
                    ImGui::SetItemDefaultFocus();
            }
        } );
}

void FinalPosAiModelsService::fetchAvailableModels_()
{
    if ( load_.state == SI::UI::AsyncLoadState::Loading )
        return;
    load_.state = SI::UI::AsyncLoadState::Loading;
    load_.error.clear();

    FinalPosAiModels::fetchModels(
        [this]( const FinalPosAiModels::Models& models )
        {
            load_.state = SI::UI::AsyncLoadState::Loaded;
            models_.clear();
            // the wrapper is translated, the detail - the service's own words - stays English
            if ( !models )
            {
                load_.error = fmt::format( f_tr( "Failed to load models: {}" ), models.error() );
                return;
            }
            models_ = *models;
        } );
}
