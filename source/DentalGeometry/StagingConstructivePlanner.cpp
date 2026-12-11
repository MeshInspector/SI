#include "StagingConstructivePlanner.h"

#include "StagingPlanState.h"
#include "TeethContacts.h"

#include "DataModel/JawPair.h"
#include "DataModel/TeethContact.h"
#include "DataModel/TeethIPRUtils.h"
#include "DataModel/ToothStagesUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <tuple>

namespace
{

using StagingPlanState::crownCenter;
using JawSnapshot = StagingPlanState::JawSnapshot;
using StagingPlanState::CollisionSummary;

// One tooth walked through the rebuilt plan: where it is on its own strategy path and how it got there.
struct PlannedTooth
{
    std::shared_ptr<DataModel::Tooth> tooth;
    DataModel::ToothStages original;
    bool fixedSchedule = false; // immovable, or carrying key points a person or an import placed: keeps its pace
    float progress = 0.f; // position on the original plan, in original stage units
    float rate = 1.f; // pace on the current stage, in original stages per new stage
    int arrivalStage = -1; // new stage on which the tooth reached its final position
    std::vector<float> progressByStage; // index = new stage
    std::vector<MR::AffineXf3f> poseByStage; // index = new stage

    int originalFinalStage() const { return original.getFinalStageIndex(); }
    bool arrived() const { return arrivalStage >= 0; }

    // a step never overshoots a key point of the original plan, so each is met on a stage of its own
    float targetProgress() const
    {
        const auto closest = original.getClosestKeyPoints( static_cast<int>( std::floor( progress ) ) );
        const float nextKeyPointStage = closest.second ? static_cast<float>( ( *closest.second )->first )
                                                       : static_cast<float>( originalFinalStage() );
        return std::min( progress + rate, nextKeyPointStage );
    }
};

MR::AffineXf3f poseAtProgress( const PlannedTooth& planned, float progress )
{
    const DataModel::ToothStages& stages = planned.original;
    if ( progress >= static_cast<float>( stages.getFinalStageIndex() ) )
    {
        return stages.getFinalXf();
    }
    const int wholeStage = static_cast<int>( std::floor( progress ) );
    const auto closestKeyPoints = stages.getClosestKeyPoints( wholeStage );
    if ( !closestKeyPoints.first )
    {
        return stages.getInitialXf();
    }
    if ( !closestKeyPoints.second )
    {
        return ( *closestKeyPoints.first )->second.xf;
    }
    const int segmentStart = ( *closestKeyPoints.first )->first;
    const int segmentEnd = ( *closestKeyPoints.second )->first;
    const float weight =
        ( progress - static_cast<float>( segmentStart ) ) / static_cast<float>( segmentEnd - segmentStart );
    return XfUtils::slerp(
        ( *closestKeyPoints.first )->second.xf, ( *closestKeyPoints.second )->second.xf, weight,
        planned.tooth->getOrigin() );
}

bool hasKeyPointsToRespect( const DataModel::ToothStages& stages )
{
    const int initialStage = stages.getInitialStageIndex();
    const int finalStage = stages.getFinalStageIndex();
    for ( const auto& [stage, keyPoint] : stages )
    {
        if ( stage != initialStage && stage != finalStage && !keyPoint.isAlgorithmOwned() )
        {
            return true;
        }
    }
    return false;
}

struct StageDraft
{
    std::vector<MR::AffineXf3f> poses; // proposed pose per tooth for the stage being built
    std::vector<int> collidingPairs; // index of the mesial tooth of every colliding pair
};

class JawPlanner
{
public:
    JawPlanner(
        const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType,
        const StagingConstructivePlanner::PlanParams& params, StagingConstructivePlanner::PlanReport& report )
      : jawPair_( jawPair ), jawType_( jawType ), params_( params ), report_( report )
    {}

    void collectTeeth();
    bool allArrived() const;
    bool buildStages();
    void writeBack();
private:
    StageDraft draftStage() const;
    bool slowDownPushers( StageDraft& draft );
    int pusherOf( const StageDraft& draft, int pairIndex ) const;
    bool slowDown( PlannedTooth& planned );
    bool canAffordToWait( const PlannedTooth& planned, float reducedRate ) const;
    void commitStage( const StageDraft& draft );
    bool reportProgress();
    void remapIPR();

    std::shared_ptr<DataModel::JawPair> jawPair_;
    JawType jawType_;
    const StagingConstructivePlanner::PlanParams& params_;
    StagingConstructivePlanner::PlanReport& report_;
    std::vector<PlannedTooth> teeth_; // arch order
    StagingCollisions::ContactCache contacts_;
    int currentStage_ = 0;
    float reportedProgress_ = 0.f; // a progress bar may only move forward
    int originalJawFinalStage_ = 0;
    int latestStage_ = 0; // last stage the rebuilt plan may occupy
};

// The strategy's key points survive a run, so once the last run's own are dropped they are the baseline again.
void JawPlanner::collectTeeth()
{
    StagingPlanState::dropKeyPointsOf(
        jawPair_, jawType_, { DataModel::StagingKeyPointOrigin::Planner, DataModel::StagingKeyPointOrigin::Resolver } );
    originalJawFinalStage_ = DataModel::lastStageOf( jawType_ );
    latestStage_ = originalJawFinalStage_ + std::max( 0, params_.maxExtraStages );
    const auto teeth = DataModel::getTeethPresented( jawPair_, 0, jawType_ );
    for ( auto it = teeth.begin(); it != teeth.end(); ++it )
    {
        PlannedTooth planned;
        planned.tooth = ( *it ).value();
        planned.original = planned.tooth->getStages();
        planned.fixedSchedule =
            !DataModel::isToothMovable( jawPair_, ( *it ).id() ) || hasKeyPointsToRespect( planned.original );
        planned.progressByStage.push_back( 0.f );
        planned.poseByStage.push_back( planned.original.getInitialXf() );
        if ( planned.originalFinalStage() <= 0 )
        {
            planned.arrivalStage = 0;
        }
        teeth_.push_back( std::move( planned ) );
    }
}

bool JawPlanner::allArrived() const
{
    for ( const auto& planned : teeth_ )
    {
        if ( !planned.arrived() )
        {
            return false;
        }
    }
    return true;
}

StageDraft JawPlanner::draftStage() const
{
    StageDraft draft;
    draft.poses.reserve( teeth_.size() );
    for ( const auto& planned : teeth_ )
    {
        draft.poses.push_back( poseAtProgress( planned, planned.targetProgress() ) );
    }
    return draft;
}

int JawPlanner::pusherOf( const StageDraft& draft, int pairIndex ) const
{
    const PlannedTooth& tooth = teeth_[pairIndex];
    const PlannedTooth& nextTooth = teeth_[pairIndex + 1];
    const StagingPlanState::CrownPushes pushes = StagingPlanState::crownPushes(
        crownCenter( tooth.tooth, tooth.poseByStage.back() ), crownCenter( tooth.tooth, draft.poses[pairIndex] ),
        crownCenter( nextTooth.tooth, nextTooth.poseByStage.back() ),
        crownCenter( nextTooth.tooth, draft.poses[pairIndex + 1] ) );
    return pushes.tooth >= pushes.nextTooth ? pairIndex : pairIndex + 1;
}

// A tooth may only lose pace while the rest of its path still fits before the last allowed stage at full pace.
bool JawPlanner::canAffordToWait( const PlannedTooth& planned, float reducedRate ) const
{
    const float remainingAfterThisStage =
        static_cast<float>( planned.originalFinalStage() ) - ( planned.progress + reducedRate );
    const int stagesLeftAfterThisOne = latestStage_ - currentStage_;
    return remainingAfterThisStage <= static_cast<float>( stagesLeftAfterThisOne );
}

bool JawPlanner::slowDown( PlannedTooth& planned )
{
    if ( planned.fixedSchedule || planned.arrived() || planned.rate <= 0.f )
    {
        return false;
    }
    const float reducedRate = planned.rate > params_.slowRate ? params_.slowRate : 0.f;
    if ( !canAffordToWait( planned, reducedRate ) )
    {
        return false;
    }
    planned.rate = reducedRate;
    return true;
}

// Every colliding pair costs its pusher a notch of pace; a fixed-schedule pusher passes the cost to the other tooth.
bool JawPlanner::slowDownPushers( StageDraft& draft )
{
    bool changed = false;
    for ( const int pairIndex : draft.collidingPairs )
    {
        const int pusher = pusherOf( draft, pairIndex );
        const int pushed = pusher == pairIndex ? pairIndex + 1 : pairIndex;
        if ( slowDown( teeth_[pusher] ) || slowDown( teeth_[pushed] ) )
        {
            changed = true;
        }
    }
    return changed;
}

void JawPlanner::commitStage( const StageDraft& draft )
{
    for ( size_t i = 0; i < teeth_.size(); ++i )
    {
        PlannedTooth& planned = teeth_[i];
        if ( !planned.arrived() )
        {
            if ( planned.rate <= 0.f )
            {
                ++report_.waitCount;
            }
            else if ( planned.rate < 1.f )
            {
                ++report_.slowStepCount;
            }
            planned.progress = planned.targetProgress();
            if ( planned.progress >= static_cast<float>( planned.originalFinalStage() ) )
            {
                planned.arrivalStage = currentStage_;
            }
        }
        planned.progressByStage.push_back( planned.progress );
        planned.poseByStage.push_back( draft.poses[i] );
    }
}

// Teeth arrive one after another and the last allowed stage is known, so both say how far the rebuild has got.
bool JawPlanner::reportProgress()
{
    if ( !params_.progressCallback )
    {
        return true;
    }
    int arrivedCount = 0;
    for ( const PlannedTooth& planned : teeth_ )
    {
        if ( planned.arrived() )
        {
            ++arrivedCount;
        }
    }
    const float arrivedShare =
        teeth_.empty() ? 1.f : static_cast<float>( arrivedCount ) / static_cast<float>( teeth_.size() );
    const float stageShare =
        latestStage_ > 0 ? static_cast<float>( currentStage_ ) / static_cast<float>( latestStage_ ) : 1.f;
    reportedProgress_ = std::clamp( std::max( { reportedProgress_, arrivedShare, stageShare } ), 0.f, 1.f );
    return params_.progressCallback( reportedProgress_ );
}

bool JawPlanner::buildStages()
{
    const float threshold = StagingCollisions::collisionThreshold();

    while ( !allArrived() )
    {
        ++currentStage_;
        for ( auto& planned : teeth_ )
        {
            planned.rate = 1.f;
        }

        StageDraft draft = draftStage();
        for ( int attempt = 0; attempt < static_cast<int>( teeth_.size() ) * 3; ++attempt )
        {
            draft.collidingPairs.clear();
            for ( size_t i = 0; i + 1 < teeth_.size(); ++i )
            {
                const DataModel::ToothPairId toothPair{
                    teeth_[i].tooth->getToothID(), teeth_[i + 1].tooth->getToothID() };
                const float furtherAlong = std::max( teeth_[i].targetProgress(), teeth_[i + 1].targetProgress() );
                // the IPR planned for the pair counts once the further-along tooth has passed its stage
                const float distance =
                    StagingCollisions::cachedContactGeometry(
                        contacts_, teeth_[i].tooth, teeth_[i + 1].tooth, draft.poses[i], draft.poses[i + 1] )
                        .value_or( 0.f ) +
                    TeethContacts::totalStageIPR( *jawPair_, toothPair, static_cast<int>( std::floor( furtherAlong ) ) )
                        .value_or( 0.f );
                if ( distance < threshold )
                {
                    draft.collidingPairs.push_back( static_cast<int>( i ) );
                }
            }
            if ( draft.collidingPairs.empty() || !slowDownPushers( draft ) )
            {
                break;
            }
            draft = draftStage();
        }
        commitStage( draft );
        if ( !reportProgress() )
        {
            return false;
        }
    }
    return true;
}

// Fixed-schedule teeth keep their stages; for the rest, poses between two pace breaks follow from the slerp alone.
bool isProfileBreak( const PlannedTooth& planned, int stage )
{
    const auto& progress = planned.progressByStage;
    const float paceBefore = progress[stage] - progress[stage - 1];
    const float paceAfter = progress[stage + 1] - progress[stage];
    return std::abs( paceAfter - paceBefore ) > 1e-4f;
}

// The key point of the original plan the tooth leaves on this stage, if it stands on one.
std::optional<DataModel::StagingKeyPoint> originalKeyPointLeftAt( const PlannedTooth& planned, int stage )
{
    const auto& progress = planned.progressByStage;
    const float here = progress[stage];
    if ( here != std::floor( here ) || progress[stage + 1] <= here )
    {
        return std::nullopt;
    }
    const int originalStage = static_cast<int>( here );
    const DataModel::ToothStages& original = planned.original;
    if ( originalStage == original.getInitialStageIndex() || originalStage == original.getFinalStageIndex() ||
         !original.hasKeyPoint( originalStage ) )
    {
        return std::nullopt;
    }
    return original.getKeyPoint( originalStage );
}

void JawPlanner::writeBack()
{
    for ( PlannedTooth& planned : teeth_ )
    {
        if ( planned.fixedSchedule || planned.arrivalStage <= 1 )
        {
            continue;
        }
        DataModel::ToothStages& stages = planned.tooth->getStages();
        stages.initStages();
        for ( int extra = 0; extra < planned.arrivalStage - 1; ++extra )
        {
            stages.insert( 1 );
        }
        for ( int stage = 1; stage < planned.arrivalStage; ++stage )
        {
            // the strategy's key point keeps its origin and its filters, so the next run finds the prescription
            if ( const auto original = originalKeyPointLeftAt( planned, stage ) )
            {
                stages.setKeyPoint( stage, *original );
            }
            else if ( isProfileBreak( planned, stage ) )
            {
                stages.setKeyPoint(
                    stage,
                    DataModel::StagingKeyPoint::withOrigin(
                        planned.poseByStage[stage], DataModel::StagingKeyPointOrigin::Planner ) );
            }
        }
        StagingPlanState::collapseWaits( stages, DataModel::StagingKeyPointOrigin::Planner );
    }

    StagingPlanState::setJawFinalStage( jawType_, DataModel::getTeethFinalStageIndex( jawPair_, jawType_ ) );
    remapIPR();
}

// An IPR planned for original stage j moves to the first new stage on which the pair has progressed that far.
void JawPlanner::remapIPR()
{
    auto& iprData = jawPair_->getIPRref();
    for ( size_t i = 0; i + 1 < teeth_.size(); ++i )
    {
        const DataModel::ToothPairId toothPair{ teeth_[i].tooth->getToothID(), teeth_[i + 1].tooth->getToothID() };
        const auto it = iprData.find( toothPair );
        if ( it == iprData.end() )
        {
            continue;
        }
        std::map<int, float> remapped;
        for ( const auto& [originalStage, value] : it->second )
        {
            int newStage = static_cast<int>( teeth_[i].progressByStage.size() ) - 1;
            for ( size_t stage = 0; stage < teeth_[i].progressByStage.size(); ++stage )
            {
                const float furtherAlong =
                    std::max( teeth_[i].progressByStage[stage], teeth_[i + 1].progressByStage[stage] );
                if ( furtherAlong >= static_cast<float>( originalStage ) )
                {
                    newStage = static_cast<int>( stage );
                    break;
                }
            }
            remapped[newStage] += value;
        }
        it->second = std::move( remapped );
    }
}

} // namespace

namespace StagingConstructivePlanner
{

PlanReport rebuildStagingStageByStage( const std::shared_ptr<DataModel::JawPair>& jawPair, const PlanParams& params )
{
    PlanReport report;
    if ( !jawPair )
    {
        return report;
    }

    const std::vector<JawType> jaws = StagingPlanState::jawsOf( params.jawType );
    for ( const JawType jawType : jaws )
    {
        StagingCollisions::DetectParams endpointParams;
        endpointParams.jawType = jawType;
        if ( !StagingCollisions::detectInitialPositionCollisions( jawPair, endpointParams ).empty() )
        {
            report.skippedOnInitialPosition = true;
            return report;
        }
        if ( !StagingCollisions::detectFinalPositionCollisions( jawPair, endpointParams ).empty() )
        {
            report.skippedOnFinalPosition = true;
            return report;
        }
    }

    // taken before either jaw is touched, so a cancel on the second jaw puts the first one back as well
    std::vector<JawSnapshot> snapshotsAtStart;
    for ( const JawType jawType : jaws )
    {
        snapshotsAtStart.push_back( StagingPlanState::takeJawSnapshot( jawPair, jawType ) );
    }

    for ( size_t jawIndex = 0; jawIndex < jaws.size(); ++jawIndex )
    {
        const JawType jawType = jaws[jawIndex];
        const CollisionSummary before = StagingPlanState::measureJaw( jawPair, jawType );
        report.problemToothCountBefore += before.problemTeeth;
        report.maxDepthBefore = std::max( report.maxDepthBefore, before.maxDepth );
        const int countBeforeThisJaw = DataModel::StageController::instance().count( jawType );
        report.stageCountBefore = std::max( report.stageCountBefore, countBeforeThisJaw );

        const JawSnapshot snapshot = StagingPlanState::takeJawSnapshot( jawPair, jawType );
        PlanParams jawParams = params;
        jawParams.progressCallback = MR::subprogress( params.progressCallback, jawIndex, jaws.size() );
        JawPlanner planner( jawPair, jawType, jawParams, report );
        planner.collectTeeth();
        if ( !planner.buildStages() )
        {
            for ( size_t restored = 0; restored < jaws.size(); ++restored )
            {
                StagingPlanState::restoreJaw( jawPair, jaws[restored], snapshotsAtStart[restored] );
            }
            report.canceled = true;
            return report;
        }
        planner.writeBack();

        const CollisionSummary after = StagingPlanState::measureJaw( jawPair, jawType );
        if ( !StagingPlanState::isAcceptable( after, before ) || !StagingPlanState::isBetter( after, before ) )
        {
            Logs::debug(
                "planner: {} jaw rebuilt to {} from {}, not kept", toString( jawType ),
                StagingPlanState::toString( after ), StagingPlanState::toString( before ) );
            StagingPlanState::restoreJaw( jawPair, jawType, snapshot );
            report.keptOriginalPlan = true;
        }
        else
        {
            Logs::debug(
                "planner: {} jaw rebuilt to {} from {}, {} waits and {} slowed steps", toString( jawType ),
                StagingPlanState::toString( after ), StagingPlanState::toString( before ), report.waitCount,
                report.slowStepCount );
        }

        const CollisionSummary kept = StagingPlanState::measureJaw( jawPair, jawType );
        report.problemToothCountAfter += kept.problemTeeth;
        report.maxDepthAfter = std::max( report.maxDepthAfter, kept.maxDepth );
        const int countAfterThisJaw = DataModel::StageController::instance().count( jawType );
        report.stageCountAfter = std::max( report.stageCountAfter, countAfterThisJaw );
        report.addedStageCount = std::max( report.addedStageCount, countAfterThisJaw - countBeforeThisJaw );
    }
    return report;
}

} // namespace StagingConstructivePlanner
