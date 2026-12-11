#include "TeethRangeSelector.h"

#include "SmileInspectorCommonPlugins/ToothChartPlugin.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DataModel/JawQuadrant.h"

#include <algorithm>

namespace SI::UI
{

TeethRangeSelector::TeethRangeSelector( TeethSelectionMode mode ) : mode_( mode )
{
    setSymmetricRange( 4 );
}

TeethRangeSelector::JawSelection& TeethRangeSelector::selectionOf_( const JawType jawType )
{
    assert( jawType != JawType::Unknown );
    return jawSelections_[static_cast<size_t>( jawType )];
}

void TeethRangeSelector::setRange( const JawType jawType, DentalBitset teeth )
{
    if ( jawType != JawType::Upper && jawType != JawType::Lower )
        return;
    selectionOf_( jawType ) = { std::move( teeth ) };
}

void TeethRangeSelector::setSymmetricRange( int teethPerQuadrant )
{
    const int number = std::clamp( teethPerQuadrant, 1, 8 );
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto& quadrants = jawType == JawType::Upper ? DataModel::upperQuadrants : DataModel::lowerQuadrants;
        selectionOf_( jawType ) = { DentalBitset::fromCustomRange(
            ToothID::fromQuadAndNumber( quadrants.front(), number ),
            ToothID::fromQuadAndNumber( quadrants.back(), number ) ) };
    }
}

void TeethRangeSelector::moveDistalBound_( const ToothID toothId )
{
    auto& teeth = selectionOf_( toothId.jawType() ).teeth;
    ToothID firstEnd = teeth.firstId();
    ToothID lastEnd = teeth.lastId();
    ( toothId.isRightSide() == firstEnd.isRightSide() ? firstEnd : lastEnd ) = toothId;
    teeth = DentalBitset::fromCustomRange( firstEnd, lastEnd );
}

void TeethRangeSelector::selectRunByClicks_( const ToothID toothId, const bool addRegion )
{
    auto& selection = selectionOf_( toothId.jawType() );
    if ( selection.pendingEnd )
    {
        selection.teeth = selection.teeth | DentalBitset::fromCustomRange( *selection.pendingEnd, toothId );
        selection.pendingEnd.reset();
        return;
    }

    if ( !addRegion )
        selection.teeth.clear();
    selection.teeth.insert( toothId );
    selection.pendingEnd = toothId;
}

void TeethRangeSelector::clickTooth( const ToothID toothId, const bool addRegion )
{
    if ( !toothId.isValid() || toothId.isPontic() || toothId.jawType() == JawType::Unknown )
        return;

    if ( mode_ == TeethSelectionMode::Span )
        selectRunByClicks_( toothId, addRegion );
    else
        moveDistalBound_( toothId );
}

DentalBitset TeethRangeSelector::range( JawType jawType ) const
{
    if ( jawType == JawType::Unknown )
        return {};
    return jawSelections_[static_cast<size_t>( jawType )].teeth;
}

void TeethRangeSelector::drawPresetButtons( const MR::Vector2f& buttonSize, const std::string& disableReason )
{
    static constexpr std::array<std::pair<int, const char*>, 3> presets{ { { 3, "3:3" }, { 4, "4:4" }, { 5, "5:5" } } };

    const bool enabled = disableReason.empty();
    for ( size_t presetIndex = 0; presetIndex < presets.size(); ++presetIndex )
    {
        if ( presetIndex > 0 )
            ImGui::SameLine();

        const auto [teethPerQuadrant, label] = presets[presetIndex];
        ImGui::BeginDisabled( !enabled );
        if ( MR::UI::button( label, buttonSize ) )
            setSymmetricRange( teethPerQuadrant );
        ImGui::EndDisabled();
        if ( !enabled )
            ImGuiHelpers::setDisabledTooltipIfHovered( disableReason.c_str() );
    }
}

void TeethRangeSelector::drawChartRow( JawType jawType, float chartWidth, const ImVec2& pos )
{
    auto* toothChartPlugin = ToothChartPlugin::instance();
    if ( !toothChartPlugin || jawType == JawType::Unknown )
        return;

    ToothChartBehavior behavior;
    behavior.highlightRange = range( jawType );
    behavior.pressed = [this]( const ToothID toothId )
    {
        clickTooth( toothId, ImGui::GetIO().KeyCtrl );
    };
    toothChartPlugin->drawTeethRow( jawType, chartWidth, pos, behavior );
}

} // namespace SI::UI
