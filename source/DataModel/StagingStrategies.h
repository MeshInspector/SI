#pragma once

#include "exports.h"

#include "JawPair.h"
#include "JawType.h"
#include "ToothStages.h"

#include <memory>
#include <string>
#include <vector>

namespace StagingStrategies
{

enum class Strategy
{
    Simple,
    DistalizationHalf,
    DistalizationThird,
    DistalizationFrog
};

const std::vector<std::string> strategyNames = {
    "Simple", "Distalization 1/2", "Distalization 1/3", "Frog Distalization" };

enum class StagingSpeed
{
    Average,
    Maximum
};

const std::vector<std::string> stagingSpeedNames = { "Average", "Maximum" };

struct CommonStrategyParams
{
    StagingSpeed speed = StagingSpeed::Average;
    bool quadrantWise = false;
    int startStage = 0; // strategy is applied starting from this stage
    DataModel::ToothMotionType motionType =
        DataModel::ToothMotionType::All; // strategy may be applied only to rotation or translation
};

DATAMODEL_API void applySimpleStrategy(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, const CommonStrategyParams& params );

struct DistalizationStrategyParams : CommonStrategyParams
{
    int fraction = 2;
};
DATAMODEL_API void applyDistalizationStrategy(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, const DistalizationStrategyParams& params );

struct FrogDistalizationStrategyParams : CommonStrategyParams
{
    int iterationStageCount = 4; // how many stages to move before jumping to the next group
};
DATAMODEL_API void applyFrogDistalizationStrategy(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType,
    const FrogDistalizationStrategyParams& params );

} // namespace StagingStrategies
