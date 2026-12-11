#pragma once
#include "exports.h"

#include "ToothPairId.h"

namespace DataModel
{

struct TeethIPR
{
    float iprValue = FLT_MAX;

    ToothPairId toothPair;
    int stageNumber = INT_MAX;

    MLHELPERS_REFLECTED(("toothPair", toothPair)("iprValue", iprValue)("stageNumber", stageNumber))
};

} // namespace DataModel
