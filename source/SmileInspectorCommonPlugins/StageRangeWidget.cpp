#include "StageRangeWidget.h"

#include "SIUIElements.h"

#include "DataModelUtils/i18n.h"

#include "DataModel/ToothStagesUtils.h"

namespace
{

// Stages are exported up to the final stage of the longest jaw, so a jaw without a final position of its own still
// carries the range over the aligners of the other jaw and the range has to stay editable.
int sLastEditableStage( const JawType jawType )
{
    return std::max( DataModel::lastStageOf( jawType ), 1 );
}

} // namespace

namespace SI::UI
{

StageRangeEdit drawStageRangeSliders( int& stageStart, int& stageEnd, JawType jawType )
{
    const int lastAvailableStage = sLastEditableStage( jawType );

    // the sliders see the end as a stage; the range keeps "till the end" for one dragged up to the last stage
    int shownStart = stageStart;
    int shownEnd = std::min( stageEnd, lastAvailableStage );
    StageRangeEdit result = drawStageRangeSliders( shownStart, shownEnd, 0, lastAvailableStage );
    if ( !result.changed )
        return result;

    if ( shownEnd >= lastAvailableStage )
        shownEnd = std::numeric_limits<int>::max();

    result.changed = shownStart != stageStart || shownEnd != stageEnd;
    stageStart = shownStart;
    stageEnd = shownEnd;
    return result;
}

StageRangeEdit drawStageRangeSliders( int& stageStart, int& stageEnd, const int firstStage, const int lastStage )
{
    StageRangeEdit result;

    int shownStart = std::clamp( stageStart, firstStage, lastStage );
    int shownEnd = std::clamp( stageEnd, shownStart, lastStage );

    // one track, the start and the end grabs on it: they stop at each other, so the range never turns over
    const bool edited = SI::UI::rangeSlider( _tr( "Stages" ), shownStart, shownEnd, firstStage, lastStage );
    result.editStarted = ImGui::IsItemActivated();
    result.editFinished = ImGui::IsItemDeactivatedAfterEdit();
    if ( !edited )
        return result;

    result.changed = shownStart != stageStart || shownEnd != stageEnd;
    stageStart = shownStart;
    stageEnd = shownEnd;
    return result;
}

std::string stageRangeToString( int stageStart, int stageEnd, JawType jawType )
{
    const int lastAvailableStage = sLastEditableStage( jawType );

    if ( stageStart > lastAvailableStage || stageEnd < stageStart )
        return std::to_string( stageStart ) + "-" + std::to_string( stageEnd );

    const std::string endStr = stageEnd >= lastAvailableStage ? s_tr( "last" ) : std::to_string( stageEnd );
    return std::to_string( stageStart ) + "-" + endStr;
}

} // namespace SI::UI
