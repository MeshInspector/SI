#pragma once

#include "exports.h"

#include "StagingCollisions.h"

#include "MRMesh/MRProgressCallback.h"

#include <functional>

// Clears collisions of teeth along staging plan: holds colliding teeth back on their path, adds IPR where that cannot
namespace StagingCollisionResolve
{

// The three candidates a run tries, in this order.
enum class ResolvePhase
{
    Planner, // the stage-by-stage planner on the whole stage budget
    PlannerWithResolver, // the planner on its share of the budget, then the resolver finishing its plan
    Resolver // the resolver alone, on the plan the strategy produced
};

// Where a run has got to, for a progress display.
struct ResolveProgress
{
    ResolvePhase phase = ResolvePhase::Planner;
    int problemTeeth = 0; // teeth still taking part in a collision
    float maxDepth = 0.f; // deepest overlap left, mm
};

// Reports how far the run has got, in [0,1]; returning false stops it and leaves the plan exactly as it was.
using ResolveProgressCallback = std::function<bool( float, const ResolveProgress& )>;

struct ResolveParams
{
    JawType jawType = JawType::Unknown; // Unknown - both jaws
    bool skipOnFinalPositionCollisions = true; // do not touch staging while the final position overlaps
    bool skipOnInitialPositionCollisions = true; // nor while the initial position overlaps
    int maxExtraStages = 7; // how many stages the resolver may append to the plan to clear collisions
    int maxIterations = 200; // hard stop for the resolve loop
    int holdStrengthSteps = 4; // how many hold strengths are tried on a collision, from the mildest down
    int plannerStageShare = 5; // stages of the budget the planner may spend before the resolver finishes on top
    bool stopAtFirstCleanCandidate = true; // a clean candidate ends the run; else all three run and the shortest wins
    float maxIPRPerContact = 0.5f; // mm a contact's allowance permits in total, as the IPR editor has it
    float iprStep = 0.1f; // mm the IPR editor works in; a value off this grid the doctor cannot adjust
};

// Which of the candidates a run kept.
enum class ResolveWinner
{
    Unchanged, // nothing beat the plan as it was handed in
    Planner, // the stage-by-stage planner on the whole budget
    PlannerWithResolver, // the planner on its share of the budget, the resolver finishing on top
    Resolver // the resolver alone
};

DENTALGEOMETRY_API const char* toString( ResolveWinner winner );

// What the greedy resolver did to the plan, by kind of change; all zero when the planner alone won.
struct ResolverSteps
{
    int applied = 0; // every change applied, whichever kind
    int advancedArrivals = 0; // a tooth in front made to arrive earlier
    int delayedArrivals = 0; // a tooth made to arrive later
    int holds = 0; // a tooth held back over a stretch of stages
    int lengthenedForHold = 0; // a stage added so that a hold could be applied
};

struct ResolveReport
{
    int collisionCountBefore = 0;
    int collisionCountAfter = 0;
    float maxDepthBefore = 0.f;
    float maxDepthAfter = 0.f;
    ResolverSteps steps;
    int addedStageCount = 0;
    float iprAddedAlong = 0.f; // mm of relief the run planned itself, over all its rounds
    bool noIPRAllowanceLeft = false; // every contact still colliding has spent what its limit allows
    // teeth in at least one collision anywhere in the plan; unlike a collision count, unmoved by a longer plan
    int problemToothCountBefore = 0;
    int problemToothCountAfter = 0;
    bool skippedOnFinalPosition = false; // the final position itself overlaps, so staging cannot be made clean
    bool skippedOnInitialPosition = false; // the initial position itself overlaps, which staging cannot change
    bool canceled = false; // the progress callback stopped the run; the plan is the one the run started from
    ResolveWinner winner = ResolveWinner::Resolver; // a run of the resolver alone can only have been won by it
    std::vector<StagingCollisions::StageCollision> finalPositionCollisions;
    std::vector<StagingCollisions::StageCollision> initialPositionCollisions;
    std::vector<StagingCollisions::StageCollision> unresolved;

    // Deepest overlap of the initial position, 0 when it is clean.
    float maxInitialPositionDepth() const
    {
        float maxDepth = 0.f;
        for ( const auto& collision : initialPositionCollisions )
        {
            maxDepth = std::max( maxDepth, collision.depth );
        }
        return maxDepth;
    }

    // Deepest overlap of the final position, 0 when it is clean.
    float maxFinalPositionDepth() const
    {
        float maxDepth = 0.f;
        for ( const auto& collision : finalPositionCollisions )
        {
            maxDepth = std::max( maxDepth, collision.depth );
        }
        return maxDepth;
    }
};

// Resolve parameters as configured in clinical.StagingCollisionResolve.
DENTALGEOMETRY_API ResolveParams configuredResolveParams();

// Parameters this session resolves with: seeded from the config, editable in the settings dialog.
DENTALGEOMETRY_API ResolveParams& sessionResolveParams();

// Holds colliding teeth back on their own path; lengthens the plan when the catch-up would break a per-stage limit.
DENTALGEOMETRY_API ResolveReport resolveStageCollisions(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ResolveParams& params,
    const ResolveProgressCallback& progressCallback = {} );

// One contact staging could not clear, and the IPR that would clear it.
struct IPRReliefStep
{
    DataModel::ToothPairId toothPair;
    int stage = 0; // the stage the pair first collides on, told apart from where the IPR is planned
    float value = 0.f; // mm to add on that stage
};

struct IPRReliefPlan
{
    std::vector<IPRReliefStep> steps;
    float totalValue = 0.f; // mm over all the contacts
    int shortOfNeedCount = 0; // contacts where the per-contact limit allows less than the collision needs
};

// The smallest on-grid IPR that lifts each of @p collisions clear, never past @p maxValuePerContact; changes nothing.
DENTALGEOMETRY_API IPRReliefPlan planIPRRelief(
    const std::shared_ptr<DataModel::JawPair>& jawPair,
    const std::vector<StagingCollisions::StageCollision>& collisions, float maxValuePerContact, float step );

// Puts the planned IPR on the first stage of the plan, where a strategy leaves it and a rebuild cannot move it.
DENTALGEOMETRY_API void applyIPRReliefAtPlanStart(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const IPRReliefPlan& plan );

// Tries the planner, the planner on its share with the resolver on top, and the resolver alone; keeps the best.
DENTALGEOMETRY_API ResolveReport resolveStageCollisionsBestOfThree(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ResolveParams& params,
    const ResolveProgressCallback& progressCallback = {} );

// Puts @p relief on the plan's start and resolves again from it; the last run's plan with the IPR is kept if better.
DENTALGEOMETRY_API ResolveReport resolveWithAddedIPR(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ResolveParams& params, const IPRReliefPlan& relief,
    const ResolveProgressCallback& progressCallback = {} );

} // namespace StagingCollisionResolve
