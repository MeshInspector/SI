#include "StagingResolveRun.h"

#include "DataModel/JawPair.h"
#include "DataModel/ToothStagesUtils.h"

#include <algorithm>

namespace StagingResolveRun
{

using StagingPlanState::jawsOf;
using StagingPlanState::restoreJaw;
using StagingPlanState::summarize;
using StagingPlanState::takeJawSnapshot;

const ConfiguredResolveParams& configuredParams()
{
    return MLHelpers::getConfig<ConfiguredResolveParams, "clinical.StagingCollisionResolve">();
}

std::string jawText( JawType jawType )
{
    return jawType == JawType::Unknown ? "both jaws" : fmt::format( "the {} jaw", toString( jawType ) );
}

std::string toothPairText( const DataModel::ToothPairId& toothPair )
{
    return fmt::format( "{}-{}", toothPair.toothId.fdi(), toothPair.nextToothId.fdi() );
}

bool askProgress( RunProgress& progress )
{
    if ( progress.callback && !progress.canceled )
    {
        progress.canceled = !( *progress.callback )( progress.reported, progress.state );
    }
    return !progress.canceled;
}

void setProgress( RunProgress& progress, float value, const JawPenalty& penalty )
{
    // a free search is allowed to make the jaw worse on the way, but a progress bar may only move forward
    progress.reported = std::clamp( std::max( progress.reported, value ), 0.f, 1.f );
    progress.state.problemTeeth = penalty.problemTeeth;
    progress.state.maxDepth = penalty.maxDepth;
}

std::vector<StageCollision> detectCollisions( ResolveContext& context )
{
    return StagingCollisions::detectStageCollisions( context.jawPair, context.detectParams, &context.contactCache );
}

JawPenalty measureJaw( ResolveContext& context )
{
    const JawPenalty penalty = summarize( detectCollisions( context ) );
    // every candidate of every attempt is weighed here, which makes it the place to answer the Cancel button
    askProgress( context.progress );
    return penalty;
}

RunSnapshot snapshotRun( ResolveContext& context, const JawPenalty& penalty )
{
    RunSnapshot snapshot;
    for ( const JawType jawType : jawsOf( context.detectParams.jawType ) )
    {
        snapshot.jaws.emplace( jawType, takeJawSnapshot( context.jawPair, jawType ) );
    }
    snapshot.penalty = penalty;
    return snapshot;
}

void restoreRun( ResolveContext& context, const RunSnapshot& snapshot )
{
    for ( const auto& [jawType, jawSnapshot] : snapshot.jaws )
    {
        restoreJaw( context.jawPair, jawType, jawSnapshot );
    }
}

int stagesAddedSince( const RunSnapshot& start )
{
    int added = 0;
    for ( const auto& [jawType, jawSnapshot] : start.jaws )
    {
        added = std::max( added, DataModel::lastStageOf( jawType ) - jawSnapshot.finalStage );
    }
    return added;
}

void describeCollisions( const std::vector<StageCollision>& collisions, int& count, float& maxDepth, int& problemTeeth )
{
    const JawPenalty penalty = summarize( collisions );
    count = static_cast<int>( collisions.size() );
    maxDepth = penalty.maxDepth;
    problemTeeth = penalty.problemTeeth;
}

void describeUnchanged( StagingCollisionResolve::ResolveReport& report, std::vector<StageCollision> collisions )
{
    describeCollisions(
        collisions, report.collisionCountBefore, report.maxDepthBefore, report.problemToothCountBefore );
    report.collisionCountAfter = report.collisionCountBefore;
    report.maxDepthAfter = report.maxDepthBefore;
    report.problemToothCountAfter = report.problemToothCountBefore;
    report.unresolved = std::move( collisions );
}

} // namespace StagingResolveRun
