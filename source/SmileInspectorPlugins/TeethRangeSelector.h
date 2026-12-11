#pragma once
#include "exports.h"

#include "DataModel/DentalBitset.h"
#include "DataModel/JawType.h"
#include "DataModel/ToothId.h"

#include "MRMesh/MRVector2.h"

#include <imgui.h>

#include <array>
#include <optional>
#include <string>

namespace SI::UI
{

enum class TeethSelectionMode
{
    SymmetricFromMidline, // one distal bound per quadrant, moved by a click or by a preset
    Span, // two clicks take a run of teeth; CTRL keeps what is selected and adds another run to it
};

// The teeth picked on a tooth chart row, per jaw
class TeethRangeSelector
{
public:
    SMILEINSPECTORPLUGINS_API explicit TeethRangeSelector(
        TeethSelectionMode mode = TeethSelectionMode::SymmetricFromMidline );

    // the same number of teeth from the midline in every quadrant, 1 to 8: 3 gives the 3:3 range
    SMILEINSPECTORPLUGINS_API void setSymmetricRange( int teethPerQuadrant );

    // the teeth of one jaw, for a caller that works the set out itself - a preset that is not symmetric
    SMILEINSPECTORPLUGINS_API void setRange( const JawType jawType, DentalBitset teeth );

    // empty for a jaw type that is neither Upper nor Lower
    SMILEINSPECTORPLUGINS_API DentalBitset range( JawType jawType ) const;

    // the 3:3, 4:4 and 5:5 buttons in one row, styled by the caller; a non-empty disableReason disables them
    SMILEINSPECTORPLUGINS_API void drawPresetButtons(
        const MR::Vector2f& buttonSize, const std::string& disableReason = {} );
    // one row of the tooth chart, the selected teeth highlighted; a click edits them the way the mode says
    SMILEINSPECTORPLUGINS_API void drawChartRow( JawType jawType, float chartWidth, const ImVec2& pos );
    // what a click on a chart tooth does; addRegion is the Ctrl of the Span mode, a pontic is ignored
    SMILEINSPECTORPLUGINS_API void clickTooth( ToothID toothId, bool addRegion = false );
private:
    struct JawSelection
    {
        DentalBitset teeth;
        std::optional<ToothID> pendingEnd;
    };

    JawSelection& selectionOf_( JawType jawType );

    void moveDistalBound_( ToothID toothId );
    void selectRunByClicks_( ToothID toothId, bool addRegion );

    TeethSelectionMode mode_;
    std::array<JawSelection, 2> jawSelections_;
};

} // namespace SI::UI
