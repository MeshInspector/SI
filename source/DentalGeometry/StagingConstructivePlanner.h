#pragma once

#include "exports.h"

#include "StagingCollisions.h"

#include "MRMesh/MRProgressCallback.h"

namespace StagingConstructivePlanner
{

struct PlanParams
{
    JawType jawType = JawType::Unknown; // Unknown - both jaws
    int maxExtraStages = 7; // how many stages the rebuilt plan may be longer than the strategy's
    float slowRate = 0.5f; // the reduced pace a pushing tooth drops to before it stops altogether
    MR::ProgressCallback progressCallback; // reports how far the rebuild is; returning false stops it
};

struct PlanReport
{
    int problemToothCountBefore = 0;
    int problemToothCountAfter = 0;
    float maxDepthBefore = 0.f;
    float maxDepthAfter = 0.f;
    int stageCountBefore = 0;
    int stageCountAfter = 0;
    int addedStageCount = 0; // stages added to the jaw that grew most, which is how a stage budget is counted
    int waitCount = 0; // stage steps a tooth spent standing still
    int slowStepCount = 0; // stage steps a tooth spent at the reduced pace
    bool keptOriginalPlan = false; // the rebuilt plan was no better and the strategy's plan was put back
    bool skippedOnInitialPosition = false;
    bool skippedOnFinalPosition = false;
    bool canceled = false; // the progress callback stopped the rebuild and the strategy's plan was put back
};

// Rebuilds the schedule stage by stage: every tooth at its strategy pace, the pusher of a colliding pair slowed down.
DENTALGEOMETRY_API PlanReport
rebuildStagingStageByStage( const std::shared_ptr<DataModel::JawPair>& jawPair, const PlanParams& params );

} // namespace StagingConstructivePlanner
