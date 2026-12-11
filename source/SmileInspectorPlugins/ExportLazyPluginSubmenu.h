#pragma once

#include "ExportDataSupplier.h"

struct FillersRangeUIState
{
    bool initialized = false;
    int a = 0;
    int b = 0;
    std::vector<uint8_t> upperMask;
    std::vector<uint8_t> lowerMask;
};

bool DrawFillerRangeEditor(
    FillersRangeUIState& ui,
    std::unordered_map<StageAndJaw, std::unordered_map<std::pair<ToothID, ToothID>, FillerSetup>>& fillersSetup,
    int currentStage );
