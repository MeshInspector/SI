#include "StagingCollisionResolve.h"
#include "StagingCollisions.h"
#include "StagingConstructivePlanner.h"
#include "StagingPlanState.h"
#include "StagingResolveRun.h"

#include "DataModel/JawPair.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace StagingCollisionResolve
{

namespace
{

using StagingResolveRun::configuredParams;
using StagingResolveRun::describeCollisions;
using StagingResolveRun::describeUnchanged;
using StagingResolveRun::detectCollisions;
using StagingResolveRun::JawPenalty;
using StagingResolveRun::jawText;
using StagingResolveRun::measureJaw;
using StagingResolveRun::ResolveContext;
using StagingResolveRun::restoreRun;
using StagingResolveRun::RunSnapshot;
using StagingResolveRun::snapshotRun;
using StagingResolveRun::StageCollision;
using StagingResolveRun::stagesAddedSince;
using StagingPlanState::isAcceptable;
using StagingPlanState::isBetter;
using StagingPlanState::movesTeethOrDepth;
using StagingPlanState::summarize;
using StagingPlanState::toString;

void takeSnapshotAsResult(
    ResolveContext& context, const std::vector<StageCollision>& collisionsAtStart, const RunSnapshot& start,
    const RunSnapshot& chosen, ResolveReport& report )
{
    describeCollisions(
        collisionsAtStart, report.collisionCountBefore, report.maxDepthBefore, report.problemToothCountBefore );
    restoreRun( context, chosen );
    report.problemToothCountAfter = chosen.penalty.problemTeeth;
    report.maxDepthAfter = chosen.penalty.maxDepth;
    report.addedStageCount = stagesAddedSince( start );
    report.unresolved = detectCollisions( context );
    report.collisionCountAfter = static_cast<int>( report.unresolved.size() );
}

ResolveReport plannerResult(
    ResolveContext& context, const std::vector<StageCollision>& collisionsAtStart, const RunSnapshot& start,
    const RunSnapshot& planned )
{
    ResolveReport report;
    report.winner = ResolveWinner::Planner;
    takeSnapshotAsResult( context, collisionsAtStart, start, planned, report );
    Logs::info(
        "Resolve Collisions: kept the planner, {} in {} added stages", toString( planned.penalty ),
        report.addedStageCount );
    return report;
}

ResolveReport pipelineResult(
    ResolveContext& context, const std::vector<StageCollision>& collisionsAtStart, const RunSnapshot& start,
    const RunSnapshot& pipelined, ResolveReport report )
{
    report.winner = ResolveWinner::PlannerWithResolver;
    takeSnapshotAsResult( context, collisionsAtStart, start, pipelined, report );
    Logs::info(
        "Resolve Collisions: kept the planner with the resolver on top, {} in {} added stages",
        toString( pipelined.penalty ), report.addedStageCount );
    return report;
}

StagingConstructivePlanner::PlanReport runPlanner(
    ResolveContext& context, int maxExtraStages, MR::ProgressCallback progressCallback )
{
    StagingConstructivePlanner::PlanParams planParams;
    planParams.jawType = context.params.jawType;
    planParams.maxExtraStages = maxExtraStages;
    planParams.progressCallback = std::move( progressCallback );
    return StagingConstructivePlanner::rebuildStagingStageByStage( context.jawPair, planParams );
}

// Each candidate reports over the whole [0,1], and gets its own stretch of the bar here.
ResolveProgressCallback phasedProgress(
    const ResolveProgressCallback& progressCallback, ResolvePhase phase, float from, float to )
{
    if ( !progressCallback )
    {
        return {};
    }
    return [progressCallback, phase, from, to]( float progress, const ResolveProgress& state )
    {
        ResolveProgress phased = state;
        phased.phase = phase;
        return progressCallback( std::lerp( from, to, progress ), phased );
    };
}

// Gives a whole run its own stretch of the bar, leaving the phase it reports untouched.
ResolveProgressCallback scaledProgress( const ResolveProgressCallback& progressCallback, float from, float to )
{
    if ( !progressCallback )
    {
        return {};
    }
    return [progressCallback, from, to]( float progress, const ResolveProgress& state )
    {
        return progressCallback( std::lerp( from, to, progress ), state );
    };
}

// The planner reports a bare fraction; the numbers shown alongside it are the ones the run last measured.
MR::ProgressCallback plannerProgress(
    const ResolveProgressCallback& progressCallback, ResolvePhase phase, float from, float to,
    const JawPenalty& lastMeasured )
{
    if ( !progressCallback )
    {
        return {};
    }
    return [progressCallback, phase, from, to, lastMeasured]( float progress )
    {
        return progressCallback(
            std::lerp( from, to, progress ),
            ResolveProgress{ phase, lastMeasured.problemTeeth, lastMeasured.maxDepth } );
    };
}

ResolveReport canceledReport( const std::vector<StageCollision>& collisionsAtStart )
{
    ResolveReport report;
    report.canceled = true;
    describeUnchanged( report, collisionsAtStart );
    return report;
}

int stagesAddedBetween( const RunSnapshot& start, const RunSnapshot& candidate )
{
    int added = 0;
    for ( const auto& [jawType, startJaw] : start.jaws )
    {
        const auto candidateJaw = candidate.jaws.find( jawType );
        if ( candidateJaw != candidate.jaws.end() )
        {
            added = std::max( added, candidateJaw->second.finalStage - startJaw.finalStage );
        }
    }
    return added;
}

// A candidate wins on the metric; on a tie the one that spent fewer stages, so a plan is never lengthened for nothing.
bool winsOver( const RunSnapshot& candidate, const RunSnapshot& best, const RunSnapshot& start )
{
    if ( isBetter( candidate.penalty, best.penalty ) )
    {
        return true;
    }
    if ( isBetter( best.penalty, candidate.penalty ) )
    {
        return false;
    }
    return stagesAddedBetween( start, candidate ) < stagesAddedBetween( start, best );
}

bool isClean( const RunSnapshot& snapshot )
{
    return snapshot.penalty.problemTeeth == 0;
}

// the three candidates take these stretches of the bar; an early exit simply jumps it forward
constexpr float cPlannerEnd = 0.1f;
constexpr float cPlannerShareEnd = 0.15f;
constexpr float cPipelineEnd = 0.55f;

// What one candidate reached: nothing when the run was canceled, and the resolver's own report where it ran.
struct Candidate
{
    std::optional<RunSnapshot> reached;
    ResolveReport report;
    bool skippedOnFinalPosition = false;
};

Candidate plannerCandidate(
    ResolveContext& context, const RunSnapshot& start, const ResolveProgressCallback& progressCallback )
{
    Candidate candidate;
    const auto planReport = runPlanner(
        context, context.params.maxExtraStages,
        plannerProgress( progressCallback, ResolvePhase::Planner, 0.f, cPlannerEnd, start.penalty ) );
    if ( planReport.canceled || planReport.skippedOnFinalPosition )
    {
        restoreRun( context, start );
        candidate.skippedOnFinalPosition = planReport.skippedOnFinalPosition;
        return candidate;
    }
    candidate.reached = snapshotRun( context, measureJaw( context ) );
    Logs::debug(
        "Resolve Collisions: candidate planner leaves {} in {} added stages, {} waits and {} slowed steps",
        toString( candidate.reached->penalty ), stagesAddedBetween( start, *candidate.reached ), planReport.waitCount,
        planReport.slowStepCount );
    return candidate;
}

Candidate plannerWithResolverCandidate(
    ResolveContext& context, const RunSnapshot& start, const ResolveProgressCallback& progressCallback )
{
    Candidate candidate;
    restoreRun( context, start );
    const auto sharePlanReport = runPlanner(
        context, std::min( context.params.maxExtraStages, context.params.plannerStageShare ),
        plannerProgress(
            progressCallback, ResolvePhase::PlannerWithResolver, cPlannerEnd, cPlannerShareEnd, start.penalty ) );
    if ( sharePlanReport.canceled )
    {
        restoreRun( context, start );
        return candidate;
    }
    ResolveParams onTopParams = context.params;
    onTopParams.maxExtraStages = std::max( 0, context.params.maxExtraStages - stagesAddedSince( start ) );
    candidate.report = resolveStageCollisions(
        context.jawPair, onTopParams,
        phasedProgress( progressCallback, ResolvePhase::PlannerWithResolver, cPlannerShareEnd, cPipelineEnd ) );
    if ( candidate.report.canceled )
    {
        restoreRun( context, start );
        return candidate;
    }
    candidate.reached = snapshotRun( context, measureJaw( context ) );
    Logs::debug(
        "Resolve Collisions: candidate planner and resolver leaves {} in {} added stages",
        toString( candidate.reached->penalty ), stagesAddedBetween( start, *candidate.reached ) );
    return candidate;
}

Candidate resolverCandidate(
    ResolveContext& context, const RunSnapshot& start, const ResolveProgressCallback& progressCallback )
{
    Candidate candidate;
    restoreRun( context, start );
    candidate.report = resolveStageCollisions(
        context.jawPair, context.params,
        phasedProgress( progressCallback, ResolvePhase::Resolver, cPipelineEnd, 1.f ) );
    if ( candidate.report.canceled )
    {
        restoreRun( context, start );
        return candidate;
    }
    candidate.reached = snapshotRun( context, measureJaw( context ) );
    Logs::debug(
        "Resolve Collisions: candidate resolver leaves {} in {} added stages", toString( candidate.reached->penalty ),
        stagesAddedBetween( start, *candidate.reached ) );
    return candidate;
}

// What a run leaves the doctor to pay for: the teeth still colliding, and the IPR that would clear them. The
// order is the clinic's - IPR is confirmed by hand and is the last resort, a stage is cheap but not free.
struct BudgetOutcome
{
    JawPenalty left; // what the run did not clear, by the yardstick both searches are judged with
    float iprCost = 0.f; // mm the relief would plan for it, 0 when the run came out clean
    bool reliefCoversItAll = true; // the relief clears every contact, so what is left of the depth does not last
};

// how much of the bar the question about the plan as it stands takes; the search that may lengthen it gets the rest
constexpr float cWithinThePlanEnd = 0.15f;

// a rounded-up value lands on the grid of the IPR editor, so two outcomes agreeing to a hair agree for the doctor
constexpr float cIPRCostEpsilon = 1e-4f;

BudgetOutcome outcomeOf( ResolveContext& context, const std::vector<StageCollision>& leftovers )
{
    BudgetOutcome outcome;
    outcome.left = summarize( leftovers );
    if ( !leftovers.empty() )
    {
        const auto relief =
            planIPRRelief( context.jawPair, leftovers, context.params.maxIPRPerContact, context.params.iprStep );
        outcome.iprCost = relief.totalValue;
        outcome.reliefCoversItAll = relief.shortOfNeedCount == 0;
    }
    return outcome;
}

// The planner gets out of the minima the resolver sits in; the resolver finishes what the planner only improves.
ResolveReport bestOfThreeAtBudget(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ResolveParams& params,
    const ResolveProgressCallback& progressCallback )
{
    ResolveContext context{ jawPair, {}, params, {} };
    context.detectParams.jawType = params.jawType;
    const auto collisionsAtStart = detectCollisions( context );
    const RunSnapshot start = snapshotRun( context, summarize( collisionsAtStart ) );

    const Candidate planned = plannerCandidate( context, start, progressCallback );
    if ( planned.skippedOnFinalPosition )
    {
        return resolveStageCollisions(
            jawPair, params, phasedProgress( progressCallback, ResolvePhase::Resolver, cPipelineEnd, 1.f ) );
    }
    if ( !planned.reached )
    {
        return canceledReport( collisionsAtStart );
    }
    if ( params.stopAtFirstCleanCandidate && isClean( *planned.reached ) )
    {
        return plannerResult( context, collisionsAtStart, start, *planned.reached );
    }

    const Candidate pipelined = plannerWithResolverCandidate( context, start, progressCallback );
    if ( !pipelined.reached )
    {
        return canceledReport( collisionsAtStart );
    }
    if ( params.stopAtFirstCleanCandidate && isClean( *pipelined.reached ) )
    {
        return pipelineResult( context, collisionsAtStart, start, *pipelined.reached, pipelined.report );
    }

    const Candidate resolved = resolverCandidate( context, start, progressCallback );
    if ( !resolved.reached )
    {
        return canceledReport( collisionsAtStart );
    }

    const RunSnapshot* best = &start;
    for ( const RunSnapshot* candidate : { &*resolved.reached, &*planned.reached, &*pipelined.reached } )
    {
        if ( isAcceptable( candidate->penalty, start.penalty ) && winsOver( *candidate, *best, start ) )
        {
            best = candidate;
        }
    }
    if ( best == &start || best == &*resolved.reached )
    {
        Logs::info(
            "Resolve Collisions: kept {}, {} in {} added stages",
            best == &start ? "the plan as it was" : "the resolver", toString( best->penalty ),
            stagesAddedBetween( start, *best ) );
    }

    if ( best == &start )
    {
        ResolveReport unchanged;
        unchanged.winner = ResolveWinner::Unchanged;
        takeSnapshotAsResult( context, collisionsAtStart, start, start, unchanged );
        return unchanged;
    }
    if ( best == &*planned.reached )
    {
        return plannerResult( context, collisionsAtStart, start, *planned.reached );
    }
    if ( best == &*pipelined.reached )
    {
        return pipelineResult( context, collisionsAtStart, start, *pipelined.reached, pipelined.report );
    }
    return resolved.report;
}

// One round of it: the IPR goes on the start of the plan, the jaw is resolved again from the plan the strategy
// made, and the plan the IPR was measured against is kept instead when the rebuild comes out worse.
// defined below; the IPR rounds re-run it themselves, so the press-level fixed-point loop is not nested here
ResolveReport bestOfThreeRound(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ResolveParams& params,
    const ResolveProgressCallback& progressCallback );

ResolveReport oneRoundWithAddedIPR(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ResolveParams& params, const IPRReliefPlan& relief,
    const ResolveProgressCallback& progressCallback )
{
    ResolveContext context{ jawPair, {}, params, {} };
    context.detectParams.jawType = params.jawType;
    const RunSnapshot planToRebuildFrom = snapshotRun( context, measureJaw( context ) );

    Logs::info(
        "Resolve Collisions: adding {:.2f} mm of IPR over {} contacts and resolving again from the strategy plan",
        relief.totalValue, relief.steps.size() );

    constexpr float cRebuildEnd = 0.6f;
    applyIPRReliefAtPlanStart( jawPair, relief );
    ResolveReport rebuilt = bestOfThreeRound( jawPair, params, scaledProgress( progressCallback, 0.f, cRebuildEnd ) );
    if ( rebuilt.canceled )
    {
        // nothing was agreed to, so the IPR goes back as well
        restoreRun( context, planToRebuildFrom );
        return rebuilt;
    }
    if ( rebuilt.problemToothCountAfter == 0 || rebuilt.skippedOnFinalPosition )
    {
        Logs::info( "Resolve Collisions: the added IPR cleared the case on the rebuilt plan" );
        return rebuilt;
    }
    const RunSnapshot rebuiltPlan = snapshotRun( context, measureJaw( context ) );

    // the resolve is deterministic, so this is the very plan the IPR was measured against
    restoreRun( context, planToRebuildFrom );
    ResolveReport onLastPlan =
        bestOfThreeRound( jawPair, params, scaledProgress( progressCallback, cRebuildEnd, 1.f ) );
    if ( onLastPlan.canceled )
    {
        restoreRun( context, planToRebuildFrom );
        return onLastPlan;
    }
    applyIPRReliefAtPlanStart( jawPair, relief );
    const JawPenalty withIPROnLastPlan = measureJaw( context );
    if ( !isAcceptable( withIPROnLastPlan, planToRebuildFrom.penalty ) ||
         !isBetter( withIPROnLastPlan, rebuiltPlan.penalty ) )
    {
        Logs::info(
            "Resolve Collisions: kept the rebuilt plan at {}, the last plan with the same IPR reached {}",
            toString( rebuiltPlan.penalty ), toString( withIPROnLastPlan ) );
        restoreRun( context, rebuiltPlan );
        return rebuilt;
    }
    Logs::info(
        "Resolve Collisions: kept the last plan with the IPR added at {}, the rebuild reached only {}",
        toString( withIPROnLastPlan ), toString( rebuiltPlan.penalty ) );

    onLastPlan.problemToothCountBefore = rebuilt.problemToothCountBefore;
    onLastPlan.maxDepthBefore = rebuilt.maxDepthBefore;
    onLastPlan.problemToothCountAfter = withIPROnLastPlan.problemTeeth;
    onLastPlan.maxDepthAfter = withIPROnLastPlan.maxDepth;
    onLastPlan.unresolved = detectCollisions( context );
    onLastPlan.collisionCountAfter = static_cast<int>( onLastPlan.unresolved.size() );
    return onLastPlan;
}

// A stage the plan does not need is an aligner worn for nothing. So the run first asks what the plan can do
// without any - the planner answers, being the cheap candidate and the one that spends a budget in full - and
// the answer serves twice: as the result, when it is already clean, and as the yardstick the longer plans are
// held against afterwards. Stages are kept only when they buy a tooth out of a collision or the enamel that
// would otherwise have to clear it, since the IPR is what the doctor confirms by hand and cannot take back.
ResolveReport bestOfThreeRound(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ResolveParams& params,
    const ResolveProgressCallback& progressCallback )
{
    ResolveContext context{ jawPair, {}, params, {} };
    context.detectParams.jawType = params.jawType;
    const auto collisionsAtStart = detectCollisions( context );
    const RunSnapshot start = snapshotRun( context, summarize( collisionsAtStart ) );
    Logs::info(
        "Resolve Collisions: {} start at {}, up to {} extra stages allowed", jawText( params.jawType ),
        toString( start.penalty ), params.maxExtraStages );
    if ( isClean( start ) )
    {
        Logs::info( "Resolve Collisions: nothing collides, only the final position is checked" );
        return resolveStageCollisions(
            jawPair, params, phasedProgress( progressCallback, ResolvePhase::Resolver, 0.f, 1.f ) );
    }

    ResolveParams withinThePlan = params;
    withinThePlan.maxExtraStages = 0;
    ResolveContext withinThePlanContext{ jawPair, {}, withinThePlan, {} };
    withinThePlanContext.detectParams.jawType = params.jawType;
    std::optional<BudgetOutcome> costWithinThePlan;
    Candidate withoutExtraStages;
    if ( params.maxExtraStages > 0 ) // with no stages on offer the search below is this very question
    {
        withoutExtraStages =
            plannerCandidate( withinThePlanContext, start, scaledProgress( progressCallback, 0.f, cWithinThePlanEnd ) );
        if ( !withoutExtraStages.reached && !withoutExtraStages.skippedOnFinalPosition )
        {
            restoreRun( context, start );
            return canceledReport( collisionsAtStart );
        }
        if ( withoutExtraStages.reached && isClean( *withoutExtraStages.reached ) )
        {
            Logs::info( "Resolve Collisions: the plan comes out clean without a single extra stage" );
            return plannerResult( withinThePlanContext, collisionsAtStart, start, *withoutExtraStages.reached );
        }
        if ( withoutExtraStages.reached )
        {
            costWithinThePlan = outcomeOf( withinThePlanContext, detectCollisions( withinThePlanContext ) );
        }
        restoreRun( context, start );
    }

    ResolveReport withStages =
        bestOfThreeAtBudget( jawPair, params, scaledProgress( progressCallback, cWithinThePlanEnd, 1.f ) );
    if ( withStages.canceled || withStages.skippedOnFinalPosition || withStages.addedStageCount <= 0 )
    {
        return withStages;
    }

    const BudgetOutcome costWithStages = outcomeOf( context, withStages.unresolved );
    // A deeper overlap the relief is about to remove is not worth a stage; one it cannot reach is, so the worst
    // overlap counts only where the enamel does not cover everything.
    const bool reliefEndsBoth =
        costWithinThePlan && costWithinThePlan->reliefCoversItAll && costWithStages.reliefCoversItAll;
    const bool notWorseWhereItLasts = costWithinThePlan &&
        ( reliefEndsBoth ? costWithinThePlan->left.problemTeeth <= costWithStages.left.problemTeeth
                         : isAcceptable( costWithinThePlan->left, costWithStages.left ) );
    if ( notWorseWhereItLasts && costWithinThePlan->iprCost <= costWithStages.iprCost + cIPRCostEpsilon )
    {
        Logs::info(
            "Resolve Collisions: the {} added stages buy neither a tooth nor enamel, so none are spent",
            withStages.addedStageCount );
        return plannerResult( withinThePlanContext, collisionsAtStart, start, *withoutExtraStages.reached );
    }
    Logs::info(
        "Resolve Collisions: the {} added stages are kept, without them {} and {:.2f} mm of IPR are left",
        withStages.addedStageCount, costWithinThePlan ? toString( costWithinThePlan->left ) : "nothing measured",
        costWithinThePlan ? costWithinThePlan->iprCost : 0.f );
    return withStages;
}

} // namespace

const char* toString( ResolveWinner winner )
{
    switch ( winner )
    {
    case ResolveWinner::Unchanged:
        return "the plan as it was";
    case ResolveWinner::Planner:
        return "the planner";
    case ResolveWinner::PlannerWithResolver:
        return "the planner with the resolver on top";
    default:
        return "the resolver";
    }
}

ResolveParams configuredResolveParams()
{
    const auto& configured = configuredParams();

    ResolveParams params;
    params.maxExtraStages = configured.maxExtraStages;
    params.maxIterations = configured.maxIterations;
    params.holdStrengthSteps = configured.holdStrengthSteps;
    params.plannerStageShare = configured.plannerStageShare;
    params.stopAtFirstCleanCandidate = configured.stopAtFirstCleanCandidate;
    // the grid of the IPR editor, since what the resolve may plan is what the doctor can afterwards adjust
    params.maxIPRPerContact =
        MLHelpers::getConfig<float, "technical.Plugins.IPRValuesPlugin.IPRValuesPluginParams.maxIprValue">();
    params.iprStep =
        MLHelpers::getConfig<float, "technical.Plugins.IPRValuesPlugin.IPRValuesPluginParams.incrementStep">();
    return params;
}

ResolveParams& sessionResolveParams()
{
    static ResolveParams params = configuredResolveParams();
    return params;
}

// A round keeps one search's result, whose leftover can be what the other search clears, so rounds repeat.
ResolveReport resolveStageCollisionsBestOfThree(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ResolveParams& params,
    const ResolveProgressCallback& progressCallback )
{
    if ( !jawPair )
    {
        return {};
    }

    constexpr int cMaxRounds = 4; // a round that moves something is rare, two in a row rarer; this is the safety net

    ResolveContext context{ jawPair, {}, params, {} };
    context.detectParams.jawType = params.jawType;
    const RunSnapshot whenPressed = snapshotRun( context, JawPenalty{} );
    ResolveReport report;

    for ( const JawType jawType : StagingPlanState::jawsOf( params.jawType ) )
    {
        StagingCollisions::DetectParams detectParams;
        detectParams.jawType = jawType;
        const auto jawInitial = StagingCollisions::detectInitialPositionCollisions( jawPair, detectParams );
        report.initialPositionCollisions.insert(
            report.initialPositionCollisions.end(), jawInitial.begin(), jawInitial.end() );
    }
    if ( params.skipOnInitialPositionCollisions && !report.initialPositionCollisions.empty() )
    {
        report.skippedOnInitialPosition = true;
        Logs::info(
            "Resolve Collisions: skipped, the initial position itself overlaps on {} contacts, deepest {:.3f} mm",
            report.initialPositionCollisions.size(), report.maxInitialPositionDepth() );
        describeUnchanged( report, detectCollisions( context ) );
        return report;
    }

    ResolveParams roundParams = params;
    float reportedSoFar = 0.f;
    for ( int round = 0; round < cMaxRounds; ++round )
    {
        const bool lastRound = round + 1 == cMaxRounds;
        const float roundEnd = lastRound ? 1.f : reportedSoFar + 0.5f * ( 1.f - reportedSoFar );
        ResolveReport ofRound =
            bestOfThreeRound( jawPair, roundParams, scaledProgress( progressCallback, reportedSoFar, roundEnd ) );
        reportedSoFar = roundEnd;
        bool stalled = false;
        if ( round > 0 )
        {
            if ( ofRound.canceled )
            {
                report.canceled = true;
                return report;
            }
            stalled = !movesTeethOrDepth( summarize( ofRound.unresolved ), summarize( report.unresolved ) );
            // what the doctor is shown is the whole way from the plan they pressed the button on
            ofRound.problemToothCountBefore = report.problemToothCountBefore;
            ofRound.maxDepthBefore = report.maxDepthBefore;
            ofRound.collisionCountBefore = report.collisionCountBefore;
        }
        // the round's plan is the one on screen now, so its report is the one handed back even when it moved nothing
        report = std::move( ofRound );
        report.addedStageCount = stagesAddedSince( whenPressed );
        if ( report.canceled || report.skippedOnFinalPosition || report.problemToothCountAfter == 0 )
        {
            break;
        }
        if ( stalled )
        {
            Logs::info( "Resolve Collisions: another round moved neither a tooth nor the deepest overlap, done" );
            break;
        }
        // nothing beat the plan this round, so the next would see the very same one and the search is deterministic
        if ( report.winner == ResolveWinner::Unchanged )
        {
            break;
        }
        roundParams.maxExtraStages = std::max( 0, params.maxExtraStages - report.addedStageCount );
        Logs::info(
            "Resolve Collisions: {} teeth left, another round on what this one left, {} extra stages still allowed",
            report.problemToothCountAfter, roundParams.maxExtraStages );
    }
    return report;
}

// The doctor confirms the IPR once, so one press has to finish the job: what a round leaves behind is handed to
// the next one, until the case is clean or the allowance of every contact that still collides is spent.
ResolveReport resolveWithAddedIPR(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ResolveParams& params, const IPRReliefPlan& relief,
    const ResolveProgressCallback& progressCallback )
{
    if ( !jawPair )
    {
        return {};
    }

    // a contact is never taken past its own limit, so the rounds run out on their own; this is the safety net
    constexpr int cMaxRounds = 5;

    ResolveContext context{ jawPair, {}, params, {} };
    context.detectParams.jawType = params.jawType;
    // only the plan lengths of this one are read, so it costs no measurement
    const RunSnapshot whenPressed = snapshotRun( context, JawPenalty{} );

    IPRReliefPlan nextRelief = relief;
    ResolveReport report;
    float reportedSoFar = 0.f;
    float iprSoFar = 0.f;
    for ( int round = 0; round < cMaxRounds; ++round )
    {
        // each round takes half of what is left of the bar, since how many there will be is not known in advance
        const float roundEnd = reportedSoFar + 0.5f * ( 1.f - reportedSoFar );
        ResolveReport ofRound = oneRoundWithAddedIPR(
            jawPair, params, nextRelief, scaledProgress( progressCallback, reportedSoFar, roundEnd ) );
        reportedSoFar = roundEnd;
        if ( round > 0 )
        {
            // what the doctor is shown is the whole way from the plan they pressed the button on
            ofRound.problemToothCountBefore = report.problemToothCountBefore;
            ofRound.maxDepthBefore = report.maxDepthBefore;
            ofRound.collisionCountBefore = report.collisionCountBefore;
        }
        report = std::move( ofRound );
        if ( report.canceled )
        {
            return report; // the round put its IPR back, so none of it was planned after all
        }
        iprSoFar += nextRelief.totalValue;
        report.iprAddedAlong = iprSoFar;
        report.addedStageCount = stagesAddedSince( whenPressed );
        if ( report.skippedOnFinalPosition || report.problemToothCountAfter == 0 )
        {
            return report;
        }

        nextRelief = planIPRRelief( jawPair, report.unresolved, params.maxIPRPerContact, params.iprStep );
        report.noIPRAllowanceLeft = nextRelief.steps.empty();
        if ( nextRelief.steps.empty() )
        {
            Logs::info(
                "Resolve Collisions: {} teeth are still in a collision and no contact has any allowance left",
                report.problemToothCountAfter );
            return report;
        }
        Logs::info(
            "Resolve Collisions: {} teeth left, another {:.2f} mm of IPR over {} contacts is what they need",
            report.problemToothCountAfter, nextRelief.totalValue, nextRelief.steps.size() );
    }
    return report;
}

} // namespace StagingCollisionResolve
