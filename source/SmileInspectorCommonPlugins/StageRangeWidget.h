#pragma once
#include "exports.h"

#include "DataModel/JawType.h"

namespace SI::UI
{

struct StageRangeEdit
{
    bool changed = false;
    bool editStarted = false;
    bool editFinished = false;
};

// The "Stages" range slider - a start and an end grab on one track - for an inclusive range limited by the last stage
// of `jawType`.
// stageEnd == std::numeric_limits<int>::max() means "till the end of the treatment".
// The arguments are written only while the user drags a slider.
COREPLUGINS_API StageRangeEdit drawStageRangeSliders( int& stageStart, int& stageEnd, JawType jawType );
// The same range slider over [firstStage, lastStage] as they are: the end stays a stage number at the last stage too.
// The arguments are written only while the user drags a slider.
COREPLUGINS_API StageRangeEdit
drawStageRangeSliders( int& stageStart, int& stageEnd, const int firstStage, const int lastStage );

// The range as shown to the user, e.g. "3-7" or "3-last".
COREPLUGINS_API std::string stageRangeToString( int stageStart, int stageEnd, JawType jawType );

} // namespace SI::UI
