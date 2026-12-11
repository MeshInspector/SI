#include "StagingCollisionResolve.h"

#include "StagingResolveRun.h"
#include "TeethContacts.h"

#include "DataModel/JawPair.h"
#include "DataModel/TeethContact.h"
#include "DataModel/ToothStagesUtils.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <tuple>

namespace
{

using StagingResolveRun::askProgress;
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
using StagingResolveRun::setProgress;
using StagingResolveRun::snapshotRun;
using StagingResolveRun::StageCollision;
using StagingResolveRun::stagesAddedSince;
using StagingResolveRun::toothPairText;
using StagingPlanState::crownCenterAtStage;
using StagingPlanState::isAcceptable;
using StagingPlanState::isBetter;
using StagingPlanState::jawsOf;
using StagingPlanState::movesTeethOrDepth;
using StagingPlanState::restoreJaw;
using StagingPlanState::setJawFinalStage;
using StagingPlanState::summarize;
using StagingPlanState::takeJawSnapshot;
using StagingPlanState::toString;

enum class AttemptOutcome
{
    Applied,
    NoImprovement,
    ClinicalLimit,
    NotPossible
};

const char* toString( AttemptOutcome outcome )
{
    switch ( outcome )
    {
    case AttemptOutcome::Applied:
        return "applied";
    case AttemptOutcome::NoImprovement:
        return "no improvement";
    case AttemptOutcome::ClinicalLimit:
        return "clinical limit";
    default:
        return "not possible";
    }
}

std::optional<float> contactDistance(
    ResolveContext& context, const std::shared_ptr<DataModel::Tooth>& tooth,
    const std::shared_ptr<DataModel::Tooth>& nextTooth, const MR::AffineXf3f& toothXf,
    const MR::AffineXf3f& nextToothXf, int stage )
{
    const auto geometry =
        StagingCollisions::cachedContactGeometry( context.contactCache, tooth, nextTooth, toothXf, nextToothXf );
    if ( !geometry )
    {
        return std::nullopt;
    }
    return *geometry +
        TeethContacts::totalStageIPR( *context.jawPair, { tooth->getToothID(), nextTooth->getToothID() }, stage )
            .value_or( 0.f );
}

// The tooth whose own step into this stage closes the gap: holding it back recovers more distance than its neighbour.
std::shared_ptr<DataModel::Tooth> aggressorOfCollision( ResolveContext& context, const StageCollision& collision )
{
    const auto tooth = DataModel::getTooth( context.jawPair, collision.toothPair.toothId );
    const auto nextTooth = DataModel::getTooth( context.jawPair, collision.toothPair.nextToothId );
    if ( !tooth || !nextTooth || collision.stage < 1 )
    {
        return {};
    }

    const MR::AffineXf3f toothXf = DataModel::calcToothStageTransform( tooth, collision.stage );
    const MR::AffineXf3f nextToothXf = DataModel::calcToothStageTransform( nextTooth, collision.stage );
    const MR::AffineXf3f toothPreviousXf = DataModel::calcToothStageTransform( tooth, collision.stage - 1 );
    const MR::AffineXf3f nextToothPreviousXf = DataModel::calcToothStageTransform( nextTooth, collision.stage - 1 );

    const auto holdingTooth =
        contactDistance( context, tooth, nextTooth, toothPreviousXf, nextToothXf, collision.stage );
    const auto holdingNextTooth =
        contactDistance( context, tooth, nextTooth, toothXf, nextToothPreviousXf, collision.stage );
    if ( !holdingTooth || !holdingNextTooth )
    {
        return {};
    }

    return *holdingTooth >= *holdingNextTooth ? tooth : nextTooth;
}

// Rotation can hide a good part of a tooth's motion, so who pushes whom is read off the crown alone.
struct PushAnalysis
{
    std::shared_ptr<DataModel::Tooth> pusher; // the one whose own motion closes the gap
    std::shared_ptr<DataModel::Tooth> pushed; // the one in front, moving away or standing
    bool valid = false;
};

// The pusher is the crown that steps more strongly towards the other: a collision is the one behind catching up.
PushAnalysis analysePush( ResolveContext& context, const StageCollision& collision )
{
    PushAnalysis analysis;
    const auto tooth = DataModel::getTooth( context.jawPair, collision.toothPair.toothId );
    const auto nextTooth = DataModel::getTooth( context.jawPair, collision.toothPair.nextToothId );
    if ( !tooth || !nextTooth || collision.stage < 1 )
    {
        return analysis;
    }

    const StagingPlanState::CrownPushes pushes = StagingPlanState::crownPushes(
        crownCenterAtStage( tooth, collision.stage - 1 ), crownCenterAtStage( tooth, collision.stage ),
        crownCenterAtStage( nextTooth, collision.stage - 1 ), crownCenterAtStage( nextTooth, collision.stage ) );
    const float standingStill = configuredParams().standingStillStep;
    if ( pushes.tooth < standingStill && pushes.nextTooth < standingStill )
    {
        return analysis;
    }

    analysis.valid = true;
    analysis.pusher = pushes.tooth >= pushes.nextTooth ? tooth : nextTooth;
    analysis.pushed = pushes.tooth >= pushes.nextTooth ? nextTooth : tooth;
    return analysis;
}

struct CollisionChain
{
    std::vector<std::shared_ptr<DataModel::Tooth>> teeth; // arch order, every neighbouring pair colliding on the stage
    std::shared_ptr<DataModel::Tooth> front; // the end of the chain the crowns move towards
    std::shared_ptr<DataModel::Tooth> back;
};

// Three or more teeth colliding in a row are one queue: the one at the front has to get away first.
CollisionChain collisionChainAt(
    ResolveContext& context, const std::vector<StageCollision>& collisions, const StageCollision& target )
{
    CollisionChain chain;
    std::set<DataModel::ToothPairId> collidingPairs;
    for ( const auto& collision : collisions )
    {
        if ( collision.stage == target.stage )
        {
            collidingPairs.insert( collision.toothPair );
        }
    }

    const JawType jawType = target.toothPair.toothId.jawType();
    const auto teeth = DataModel::getTeethPresented( context.jawPair, target.stage, jawType );
    std::vector<std::shared_ptr<DataModel::Tooth>> archOrder;
    for ( auto it = teeth.begin(); it != teeth.end(); ++it )
    {
        archOrder.push_back( ( *it ).value() );
    }

    int first = -1;
    for ( int i = 0; i + 1 < static_cast<int>( archOrder.size() ); ++i )
    {
        if ( archOrder[i]->getToothID() == target.toothPair.toothId &&
             archOrder[i + 1]->getToothID() == target.toothPair.nextToothId )
        {
            first = i;
            break;
        }
    }
    if ( first < 0 )
    {
        return chain;
    }

    int last = first + 1;
    const auto pairCollides = [&]( int i )
    {
        return collidingPairs.contains(
            DataModel::ToothPairId{ archOrder[i]->getToothID(), archOrder[i + 1]->getToothID() } );
    };
    while ( first > 0 && pairCollides( first - 1 ) )
    {
        --first;
    }
    while ( last + 1 < static_cast<int>( archOrder.size() ) && pairCollides( last ) )
    {
        ++last;
    }
    chain.teeth.assign( archOrder.begin() + first, archOrder.begin() + last + 1 );

    if ( target.stage < 1 )
    {
        return chain;
    }
    const MR::Vector3f alongChain = ( crownCenterAtStage( chain.teeth.back(), target.stage ) -
                                      crownCenterAtStage( chain.teeth.front(), target.stage ) )
                                        .normalized();
    float motionAlongChain = 0.f;
    for ( const auto& tooth : chain.teeth )
    {
        motionAlongChain += MR::dot(
            crownCenterAtStage( tooth, target.stage ) - crownCenterAtStage( tooth, target.stage - 1 ), alongChain );
    }
    chain.front = motionAlongChain >= 0.f ? chain.teeth.back() : chain.teeth.front();
    chain.back = motionAlongChain >= 0.f ? chain.teeth.front() : chain.teeth.back();
    return chain;
}

// The whole uninterrupted stretch of stages the pair collides on: holding a tooth back for one stage of it is futile.
std::pair<int, int> collisionRunOfPair(
    const std::vector<StageCollision>& collisions, const DataModel::ToothPairId& toothPair, int stage )
{
    std::set<int> collidingStages;
    for ( const auto& collision : collisions )
    {
        if ( collision.toothPair == toothPair )
        {
            collidingStages.insert( collision.stage );
        }
    }

    int runStart = stage;
    while ( collidingStages.contains( runStart - 1 ) )
    {
        --runStart;
    }
    int runEnd = stage;
    while ( collidingStages.contains( runEnd + 1 ) )
    {
        ++runEnd;
    }
    return { runStart, runEnd };
}

DataModel::StagingKeyPoint resolverKeyPoint( const MR::AffineXf3f& xf )
{
    return DataModel::StagingKeyPoint::withOrigin( xf, DataModel::StagingKeyPointOrigin::Resolver );
}

// Holding a tooth back lengthens the stages after it, so this is what stops trading a collision for a violation.
bool areStageStepsWithinClinicalLimits(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<DataModel::Tooth>& tooth, int fromStage,
    int toStage )
{
    const DentalContainer<DataModel::ClinicalRestriction>& stageRestrictions = jawPair->getStageRestrictions();
    const ToothID toothId = tooth->getToothID();
    if ( !stageRestrictions.index()[toothId] )
    {
        return true;
    }

    const DataModel::ToothStages& stages = tooth->getStages();
    const int firstStage = std::max( fromStage - 1, stages.getInitialStageIndex() );
    const int lastStage = std::min( toStage, stages.getFinalStageIndex() );
    for ( int stage = firstStage; stage + 1 <= lastStage; ++stage )
    {
        const float requiredStages = DataModel::findStageNumberRequirementBetweenToothTransforms(
            tooth, DataModel::calcToothStageTransform( tooth, stage ),
            DataModel::calcToothStageTransform( tooth, stage + 1 ), stageRestrictions[toothId] );
        if ( requiredStages > 1.f )
        {
            return false;
        }
    }
    return true;
}

struct TimingCandidate
{
    DataModel::ToothStages stages;
    int jawFinalStage = 0;
    JawPenalty penalty;
    int planGrowth = 0;
};

// Arriving later spreads the same movement over more stages, so every step shrinks and nothing has to catch up.
AttemptOutcome tryDelayingArrival(
    ResolveContext& context, const std::shared_ptr<DataModel::Tooth>& tooth, JawType jawType, int stageBudget,
    const JawPenalty& penaltyBefore, int& stagesAddedByAttempt )
{
    stagesAddedByAttempt = 0;
    if ( !tooth || !DataModel::isToothMovable( context.jawPair, tooth->getToothID() ) )
    {
        return AttemptOutcome::NotPossible;
    }

    DataModel::ToothStages& stages = tooth->getStages();
    const int toothFinalStage = stages.getFinalStageIndex();
    const int jawFinalStage = DataModel::lastStageOf( jawType );
    const int latestArrival = jawFinalStage + std::max( 0, stageBudget );
    if ( toothFinalStage >= latestArrival )
    {
        return AttemptOutcome::NotPossible;
    }

    const DataModel::ToothStages stagesBefore = stages;
    std::optional<TimingCandidate> best;
    bool sawClinicalLimit = false;

    for ( int extraStages = 1; toothFinalStage + extraStages <= latestArrival && !context.progress.canceled;
          ++extraStages )
    {
        stages = stagesBefore;
        setJawFinalStage( jawType, jawFinalStage );
        // addExtra would leave a key point behind at the old arrival stage, which is the opposite of arriving later
        if ( !stages.moveKeyPoint( toothFinalStage, toothFinalStage + extraStages, false ) )
        {
            break;
        }

        const int newArrival = toothFinalStage + extraStages;
        const int planGrowth = std::max( 0, newArrival - jawFinalStage );
        setJawFinalStage( jawType, jawFinalStage + planGrowth );

        if ( !areStageStepsWithinClinicalLimits( context.jawPair, tooth, 0, newArrival ) )
        {
            sawClinicalLimit = true;
            continue;
        }
        const JawPenalty penalty = measureJaw( context );
        if ( isBetter( penalty, penaltyBefore ) && ( !best || isBetter( penalty, best->penalty ) ) )
        {
            best = TimingCandidate{ stages, jawFinalStage + planGrowth, penalty, planGrowth };
        }
    }

    if ( best )
    {
        stages = best->stages;
        setJawFinalStage( jawType, best->jawFinalStage );
        stagesAddedByAttempt = best->planGrowth;
        return AttemptOutcome::Applied;
    }

    stages = stagesBefore;
    setJawFinalStage( jawType, jawFinalStage );
    return sawClinicalLimit ? AttemptOutcome::ClinicalLimit : AttemptOutcome::NoImprovement;
}

// The mirror of arriving later: the same path in fewer stages, paid for in bigger steps, so the limits decide.
AttemptOutcome tryAdvancingArrival(
    ResolveContext& context, const std::shared_ptr<DataModel::Tooth>& tooth, JawType jawType,
    const JawPenalty& penaltyBefore )
{
    if ( !tooth || !DataModel::isToothMovable( context.jawPair, tooth->getToothID() ) )
    {
        return AttemptOutcome::NotPossible;
    }

    DataModel::ToothStages& stages = tooth->getStages();
    const int toothFinalStage = stages.getFinalStageIndex();
    const auto closestKeyPoints = stages.getClosestKeyPoints( toothFinalStage - 1 );
    const int previousKeyPointStage = closestKeyPoints.first ? ( *closestKeyPoints.first )->first : 0;
    if ( toothFinalStage - previousKeyPointStage < 2 )
    {
        return AttemptOutcome::NotPossible;
    }

    const DataModel::ToothStages stagesBefore = stages;
    std::optional<TimingCandidate> best;
    bool sawClinicalLimit = false;
    for ( int earlierBy = 1; toothFinalStage - earlierBy > previousKeyPointStage && !context.progress.canceled;
          ++earlierBy )
    {
        stages = stagesBefore;
        if ( !stages.moveKeyPoint( toothFinalStage, toothFinalStage - earlierBy, false ) )
        {
            break;
        }
        if ( !areStageStepsWithinClinicalLimits( context.jawPair, tooth, 0, toothFinalStage ) )
        {
            sawClinicalLimit = true;
            break;
        }
        const JawPenalty penalty = measureJaw( context );
        if ( isBetter( penalty, penaltyBefore ) && ( !best || isBetter( penalty, best->penalty ) ) )
        {
            best = TimingCandidate{ stages, DataModel::lastStageOf( jawType ), penalty, 0 };
        }
    }

    if ( best )
    {
        stages = best->stages;
        setJawFinalStage( jawType, DataModel::getTeethFinalStageIndex( context.jawPair, jawType ) );
        return AttemptOutcome::Applied;
    }
    stages = stagesBefore;
    return sawClinicalLimit ? AttemptOutcome::ClinicalLimit : AttemptOutcome::NoImprovement;
}

// A hold cannot change any pose past the first key point after it, so that is where an attempt stops mattering.
int lastStageAffectedByHold( const DataModel::ToothStages& stages, int holdEnd )
{
    const auto closestKeyPoints = stages.getClosestKeyPoints( holdEnd + 1 );
    return closestKeyPoints.second ? ( *closestKeyPoints.second )->first : stages.getFinalStageIndex();
}

// Holds a tooth back over a run of stages inside one key point segment, so the pace changes and the path does not.
bool holdToothOverRange( const std::shared_ptr<DataModel::Tooth>& tooth, int runStart, int runEnd, float holdStrength )
{
    DataModel::ToothStages& stages = tooth->getStages();
    if ( runStart <= stages.getInitialStageIndex() || runEnd >= stages.getFinalStageIndex() )
    {
        return false;
    }

    const MR::AffineXf3f anchorXf = DataModel::calcToothStageTransform( tooth, runStart - 1 );
    // a key point inside the range is a corner the slerp would cut; one at the start repeating the anchor is not
    if ( stages.hasKeyPoint( runStart ) &&
         !XfUtils::closeEnough(
             stages.getKeyPoint( runStart ).xf, anchorXf, DataModel::ToothStages::COMBINED_XF_EPSILON ) )
    {
        return false;
    }
    for ( int stage = runStart + 1; stage <= runEnd; ++stage )
    {
        if ( stages.hasKeyPoint( stage ) )
        {
            return false;
        }
    }

    std::vector<MR::AffineXf3f> heldXfs;
    heldXfs.reserve( runEnd - runStart + 1 );
    for ( int stage = runStart; stage <= runEnd; ++stage )
    {
        heldXfs.push_back(
            XfUtils::slerp(
                anchorXf, DataModel::calcToothStageTransform( tooth, stage ), holdStrength, tooth->getOrigin() ) );
    }

    for ( int stage = runStart; stage <= runEnd; ++stage )
    {
        // the key point at the start stays as it is: a resolver copy would lose its origin and be dropped next run
        if ( stage == runStart && stages.hasKeyPoint( runStart ) )
        {
            continue;
        }
        stages.setKeyPoint( stage, resolverKeyPoint( heldXfs[stage - runStart] ) );
    }
    return true;
}

// The held range grows outwards from the deepest stage: a whole run breaks the limit, a single stage does nothing.
AttemptOutcome tryHoldingTooth(
    ResolveContext& context, const std::shared_ptr<DataModel::Tooth>& tooth, int deepestStage, int runStart, int runEnd,
    const JawPenalty& penaltyBefore )
{
    if ( !tooth || !DataModel::isToothMovable( context.jawPair, tooth->getToothID() ) )
    {
        return AttemptOutcome::NotPossible;
    }

    const DataModel::ToothStages stagesBefore = tooth->getStages();

    AttemptOutcome outcome = AttemptOutcome::NotPossible;
    const int holdSteps = std::max( 1, context.params.holdStrengthSteps );
    for ( int halfWidth = 0;
          ( deepestStage - halfWidth >= runStart || deepestStage + halfWidth <= runEnd ) && !context.progress.canceled;
          ++halfWidth )
    {
        const int holdStart = std::max( runStart, deepestStage - halfWidth );
        const int holdEnd = std::min( runEnd, deepestStage + halfWidth );
        const int windowEnd = lastStageAffectedByHold( stagesBefore, holdEnd );

        for ( int step = 1; step <= holdSteps && !context.progress.canceled; ++step )
        {
            const float holdStrength = 1.f - static_cast<float>( step ) / static_cast<float>( holdSteps );
            if ( !holdToothOverRange( tooth, holdStart, holdEnd, holdStrength ) )
            {
                tooth->getStages() = stagesBefore;
                return outcome;
            }

            if ( !areStageStepsWithinClinicalLimits( context.jawPair, tooth, holdStart, windowEnd ) )
            {
                outcome = AttemptOutcome::ClinicalLimit;
            }
            else if ( isBetter( measureJaw( context ), penaltyBefore ) )
            {
                return AttemptOutcome::Applied;
            }
            else if ( outcome != AttemptOutcome::ClinicalLimit )
            {
                outcome = AttemptOutcome::NoImprovement;
            }

            tooth->getStages() = stagesBefore;
        }
    }
    return outcome;
}

// the StageController does not follow a plan that grew, so it is told
void appendStageToPlan( const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, int stageIndex )
{
    DataModel::extendPlanByStage( jawPair, jawType, stageIndex );
    setJawFinalStage( jawType, DataModel::getTeethFinalStageIndex( jawPair, jawType ) );
}

struct CollisionTarget
{
    StageCollision collision;
    JawType jawType = JawType::Unknown;
    int runStart = 0;
    int runEnd = 0;
    std::shared_ptr<DataModel::Tooth> aggressor;
    std::shared_ptr<DataModel::Tooth> otherTooth;
    CollisionChain chain;
};

std::optional<CollisionTarget> pickTarget(
    ResolveContext& context, const std::vector<StageCollision>& collisions,
    const std::set<DataModel::ToothPairId>& hopelessPairs )
{
    const StageCollision* deepest = nullptr;
    for ( const auto& collision : collisions )
    {
        if ( hopelessPairs.contains( collision.toothPair ) )
        {
            continue;
        }
        if ( !deepest || collision.depth > deepest->depth )
        {
            deepest = &collision;
        }
    }
    if ( !deepest )
    {
        return std::nullopt;
    }

    CollisionTarget target;
    target.collision = *deepest;
    target.jawType = deepest->toothPair.toothId.jawType();
    std::tie( target.runStart, target.runEnd ) = collisionRunOfPair( collisions, deepest->toothPair, deepest->stage );
    const PushAnalysis push = analysePush( context, *deepest );
    if ( push.valid )
    {
        target.aggressor = push.pusher;
        target.otherTooth = push.pushed;
    }
    else
    {
        target.aggressor = aggressorOfCollision( context, *deepest );
        const ToothID otherToothId = target.aggressor && target.aggressor->getToothID() == deepest->toothPair.toothId
            ? deepest->toothPair.nextToothId
            : deepest->toothPair.toothId;
        target.otherTooth = DataModel::getTooth( context.jawPair, otherToothId );
    }
    target.chain = collisionChainAt( context, collisions, *deepest );
    return target;
}

// The queue empties from the front: the tooth ahead speeds up, the one behind waits, then the pair itself.
AttemptOutcome tryTimingChanges(
    ResolveContext& context, const CollisionTarget& target, int stageBudget, const JawPenalty& penaltyBefore,
    StagingCollisionResolve::ResolveReport& report )
{
    int stagesAdded = 0;
    if ( tryAdvancingArrival( context, target.chain.front, target.jawType, penaltyBefore ) == AttemptOutcome::Applied )
    {
        ++report.steps.advancedArrivals;
        return AttemptOutcome::Applied;
    }
    if ( target.chain.back &&
         tryDelayingArrival( context, target.chain.back, target.jawType, stageBudget, penaltyBefore, stagesAdded ) ==
             AttemptOutcome::Applied )
    {
        ++report.steps.delayedArrivals;
        return AttemptOutcome::Applied;
    }
    for ( const auto& tooth : { target.aggressor, target.otherTooth } )
    {
        if ( tryDelayingArrival( context, tooth, target.jawType, stageBudget, penaltyBefore, stagesAdded ) ==
             AttemptOutcome::Applied )
        {
            ++report.steps.delayedArrivals;
            return AttemptOutcome::Applied;
        }
    }
    return AttemptOutcome::NoImprovement;
}

AttemptOutcome tryHoldingEitherTooth(
    ResolveContext& context, const CollisionTarget& target, const JawPenalty& penaltyBefore )
{
    AttemptOutcome outcome = tryHoldingTooth(
        context, target.aggressor, target.collision.stage, target.runStart, target.runEnd, penaltyBefore );
    if ( outcome == AttemptOutcome::Applied )
    {
        return outcome;
    }
    const AttemptOutcome otherOutcome = tryHoldingTooth(
        context, target.otherTooth, target.collision.stage, target.runStart, target.runEnd, penaltyBefore );
    if ( otherOutcome == AttemptOutcome::Applied || outcome != AttemptOutcome::ClinicalLimit )
    {
        return otherOutcome;
    }
    return outcome;
}

// A longer plan is kept only if the hold it makes room for leaves the whole jaw better off than before the stage.
bool tryLengtheningForHold( ResolveContext& context, const CollisionTarget& target, const JawPenalty& penaltyBefore )
{
    const StagingPlanState::JawSnapshot snapshot = takeJawSnapshot( context.jawPair, target.jawType );
    appendStageToPlan( context.jawPair, target.jawType, target.runEnd + 1 );
    if ( tryHoldingEitherTooth( context, target, penaltyBefore ) == AttemptOutcome::Applied )
    {
        return true;
    }
    restoreJaw( context.jawPair, target.jawType, snapshot );
    return false;
}

// The ladder of changes tried on one target, first one that helps wins: timing, a hold, a stage so the hold fits.
bool attemptOnTarget(
    ResolveContext& context, const CollisionTarget& target, int stageBudget, const JawPenalty& penaltyBefore,
    StagingCollisionResolve::ResolveReport& report )
{
    const AttemptOutcome timingOutcome = tryTimingChanges( context, target, stageBudget, penaltyBefore, report );
    Logs::trace( "resolve:   moving an arrival: {}", toString( timingOutcome ) );
    if ( timingOutcome == AttemptOutcome::Applied )
    {
        return true;
    }

    const AttemptOutcome holdOutcome = tryHoldingEitherTooth( context, target, penaltyBefore );
    Logs::trace( "resolve:   holding a tooth back: {}", toString( holdOutcome ) );
    if ( holdOutcome == AttemptOutcome::Applied )
    {
        ++report.steps.holds;
        return true;
    }
    if ( holdOutcome != AttemptOutcome::NotPossible && stageBudget > 0 &&
         tryLengtheningForHold( context, target, penaltyBefore ) )
    {
        Logs::trace( "resolve:   a stage inserted so the hold fits" );
        ++report.steps.lengthenedForHold;
        return true;
    }
    return false;
}

} // namespace

namespace StagingCollisionResolve
{

ResolveReport resolveStageCollisions(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ResolveParams& params,
    const ResolveProgressCallback& progressCallback )
{
    ResolveReport report;
    if ( !jawPair )
    {
        return report;
    }

    for ( const JawType jawType : jawsOf( params.jawType ) )
    {
        StagingCollisions::DetectParams finalPositionParams;
        finalPositionParams.jawType = jawType;
        const auto jawFinalPositionCollisions =
            StagingCollisions::detectFinalPositionCollisions( jawPair, finalPositionParams );
        report.finalPositionCollisions.insert(
            report.finalPositionCollisions.end(), jawFinalPositionCollisions.begin(),
            jawFinalPositionCollisions.end() );
        const auto jawInitialPositionCollisions =
            StagingCollisions::detectInitialPositionCollisions( jawPair, finalPositionParams );
        report.initialPositionCollisions.insert(
            report.initialPositionCollisions.end(), jawInitialPositionCollisions.begin(),
            jawInitialPositionCollisions.end() );
    }

    ResolveContext context{ jawPair, {}, params, {} };
    context.detectParams.jawType = params.jawType;
    context.progress.callback = progressCallback ? &progressCallback : nullptr;

    if ( params.skipOnInitialPositionCollisions && !report.initialPositionCollisions.empty() )
    {
        report.skippedOnInitialPosition = true;
        Logs::info(
            "resolve: skipped, the initial position itself overlaps on {} contacts, deepest {:.3f} mm",
            report.initialPositionCollisions.size(), report.maxInitialPositionDepth() );
        describeUnchanged( report, detectCollisions( context ) );
        return report;
    }

    if ( params.skipOnFinalPositionCollisions && !report.finalPositionCollisions.empty() )
    {
        report.skippedOnFinalPosition = true;
        Logs::info(
            "resolve: skipped, the final position itself overlaps on {} contacts, deepest {:.3f} mm",
            report.finalPositionCollisions.size(), report.maxFinalPositionDepth() );
        describeUnchanged( report, detectCollisions( context ) );
        return report;
    }

    // the plan as handed in, a previous run's key points included: what a cancel puts back and the result is judged by
    std::vector<StageCollision> collisionsAtStart = detectCollisions( context );
    describeCollisions(
        collisionsAtStart, report.collisionCountBefore, report.maxDepthBefore, report.problemToothCountBefore );
    const JawPenalty penaltyAtStart = summarize( collisionsAtStart );
    Logs::debug(
        "resolve: searching {} from {}, up to {} extra stages and {} iterations", jawText( params.jawType ),
        toString( penaltyAtStart ), params.maxExtraStages, params.maxIterations );
    const RunSnapshot startState = snapshotRun( context, penaltyAtStart );

    StagingPlanState::dropKeyPointsOf( jawPair, params.jawType, { DataModel::StagingKeyPointOrigin::Resolver } );
    auto collisions = detectCollisions( context );
    RunSnapshot bestAcceptable = startState;
    JawPenalty penaltyBeforeStep = summarize( collisions );
    int stepsWithoutRealProgress = 0;
    constexpr int cMaxStepsWithoutRealProgress = 8;

    const auto trackProgress = [&]( int iteration, const JawPenalty& penalty )
    {
        const float clearedShare = penaltyAtStart.problemTeeth > 0
            ? static_cast<float>( penaltyAtStart.problemTeeth - penalty.problemTeeth ) /
                static_cast<float>( penaltyAtStart.problemTeeth )
            : 1.f;
        const float spentShare =
            static_cast<float>( iteration ) / static_cast<float>( std::max( 1, params.maxIterations ) );
        setProgress( context.progress, std::max( clearedShare, spentShare ), penalty );
        askProgress( context.progress );
    };
    trackProgress( 0, penaltyAtStart );

    // a pair nothing could be done about stays out of the way until something else changes the plan
    std::set<DataModel::ToothPairId> hopelessPairs;
    for ( int iteration = 0; iteration < params.maxIterations && !collisions.empty() && !context.progress.canceled;
          ++iteration )
    {
        const auto target = pickTarget( context, collisions, hopelessPairs );
        if ( !target )
        {
            break;
        }

        const JawPenalty penaltyBefore = summarize( collisions );
        const int stageBudget = params.maxExtraStages - stagesAddedSince( startState );
        Logs::trace(
            "resolve: iteration {}, deepest {} on stage {} at {:.3f} mm, {}, {} stages left of the budget", iteration,
            toothPairText( target->collision.toothPair ), target->collision.stage, target->collision.depth,
            toString( penaltyBefore ), stageBudget );

        if ( attemptOnTarget( context, *target, stageBudget, penaltyBefore, report ) )
        {
            ++report.steps.applied;
            hopelessPairs.clear();
            collisions = detectCollisions( context );
            const JawPenalty penaltyNow = summarize( collisions );
            stepsWithoutRealProgress =
                movesTeethOrDepth( penaltyNow, penaltyBeforeStep ) ? 0 : stepsWithoutRealProgress + 1;
            penaltyBeforeStep = penaltyNow;
            if ( isAcceptable( penaltyNow, penaltyAtStart ) && isBetter( penaltyNow, bestAcceptable.penalty ) )
            {
                bestAcceptable = snapshotRun( context, penaltyNow );
            }
            trackProgress( iteration, penaltyNow );
            Logs::trace( "resolve:   now {}", toString( penaltyNow ) );
            // a run that only shaves depth per stage is done: nothing it finds now will change a tooth
            if ( stepsWithoutRealProgress >= cMaxStepsWithoutRealProgress )
            {
                Logs::debug(
                    "resolve: stopping, {} changes in a row moved neither a tooth nor the deepest overlap",
                    stepsWithoutRealProgress );
                break;
            }
            continue;
        }
        Logs::trace( "resolve:   nothing worked, {} set aside", toothPairText( target->collision.toothPair ) );
        hopelessPairs.insert( target->collision.toothPair );
        collisions = detectCollisions( context );
        trackProgress( iteration, penaltyBefore );
    }

    report.canceled = context.progress.canceled;
    if ( report.canceled )
    {
        Logs::info( "resolve: canceled, the plan is put back the way it was handed in" );
        // the plan the run was handed is the one to hand back, and it is the one the start collisions belong to
        restoreRun( context, startState );
        describeUnchanged( report, std::move( collisionsAtStart ) );
        return report;
    }

    const JawPenalty penaltyAtEnd = summarize( collisions );
    if ( !isAcceptable( penaltyAtEnd, penaltyAtStart ) || isBetter( bestAcceptable.penalty, penaltyAtEnd ) )
    {
        restoreRun( context, bestAcceptable );
        collisions = detectCollisions( context );
    }
    for ( const JawType jawType : jawsOf( params.jawType ) )
    {
        for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair, jawType ) )
        {
            StagingPlanState::collapseWaits( tooth->getStages(), DataModel::StagingKeyPointOrigin::Resolver );
        }
    }
    report.addedStageCount = stagesAddedSince( startState );
    Logs::debug(
        "resolve: done, {} after {} changes and {} added stages, {} contacts measured and kept",
        toString( summarize( collisions ) ), report.steps.applied, report.addedStageCount,
        context.contactCache.distances.size() );

    describeCollisions( collisions, report.collisionCountAfter, report.maxDepthAfter, report.problemToothCountAfter );
    report.unresolved = std::move( collisions );
    return report;
}

} // namespace StagingCollisionResolve
