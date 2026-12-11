#pragma once

#include "StagingCollisionResolve.h"
#include "StagingCollisions.h"
#include "StagingPlanState.h"

#include "Utils/Reflection.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

// What the searches of a resolve run share, inside DentalGeometry only: context, snapshot, configured parameters.
namespace StagingResolveRun
{

using StageCollision = StagingCollisions::StageCollision;
using JawPenalty = StagingPlanState::CollisionSummary;

struct ConfiguredResolveParams
{
    int maxExtraStages;
    int maxIterations;
    int holdStrengthSteps;
    int plannerStageShare;
    float standingStillStep;
    bool stopAtFirstCleanCandidate;

    MLHELPERS_REFLECTED(("MaxExtraStages", maxExtraStages)("MaxIterations", maxIterations)("HoldStrengthSteps", holdStrengthSteps)("PlannerStageShare", plannerStageShare)("StandingStillStep", standingStillStep)("StopAtFirstCleanCandidate", stopAtFirstCleanCandidate))
};

// clinical.StagingCollisionResolve as configured; resolved once, so free to read on a hot path.
const ConfiguredResolveParams& configuredParams();

std::string jawText( JawType jawType );
std::string toothPairText( const DataModel::ToothPairId& toothPair );

// A run asks whether to stop between candidates rather than between iterations, which is what Cancel needs.
struct RunProgress
{
    const StagingCollisionResolve::ResolveProgressCallback* callback = nullptr;
    float reported = 0.f;
    StagingCollisionResolve::ResolveProgress state;
    bool canceled = false;
};

// Reports where the run is; false once the callback has asked it to stop.
bool askProgress( RunProgress& progress );
void setProgress( RunProgress& progress, float value, const JawPenalty& penalty );

// The jaw pair a run works on, how it measures it, and every contact it has measured so far.
struct ResolveContext
{
    std::shared_ptr<DataModel::JawPair> jawPair;
    StagingCollisions::DetectParams detectParams;
    const StagingCollisionResolve::ResolveParams& params;
    StagingCollisions::ContactCache contactCache;
    RunProgress progress;
};

std::vector<StageCollision> detectCollisions( ResolveContext& context );
// Measures the jaw and answers the Cancel button on the way; every candidate of every attempt passes through here.
JawPenalty measureJaw( ResolveContext& context );

// Everything a run may change on every jaw it works on, with the penalty it was measured at.
struct RunSnapshot
{
    std::map<JawType, StagingPlanState::JawSnapshot> jaws;
    JawPenalty penalty;
};

RunSnapshot snapshotRun( ResolveContext& context, const JawPenalty& penalty );
void restoreRun( ResolveContext& context, const RunSnapshot& snapshot );
// Stages the plan has grown by since @p start: the largest jaw growth, as the plan is as long as its longest jaw.
int stagesAddedSince( const RunSnapshot& start );

void describeCollisions(
    const std::vector<StageCollision>& collisions, int& count, float& maxDepth, int& problemTeeth );
// Fills a report for a run that hands the plan back as it was: after equals before, and these are the collisions.
void describeUnchanged( StagingCollisionResolve::ResolveReport& report, std::vector<StageCollision> collisions );

} // namespace StagingResolveRun
