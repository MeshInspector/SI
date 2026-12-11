#include "StagingPlanState.h"

#include "TeethContacts.h"

#include "DataModel/JawPair.h"
#include "DataModel/ToothStagesUtils.h"

#include <algorithm>
#include <set>

namespace StagingPlanState
{

struct ConfiguredMetricTolerances
{
    float depthEpsilon;
    float totalDepthEpsilon;

    MLHELPERS_REFLECTED(("DepthEpsilon", depthEpsilon)("TotalDepthEpsilon", totalDepthEpsilon))
};

// getConfig resolves its item once and hands back a reference, so this costs nothing on the hot path
const ConfiguredMetricTolerances& tolerances()
{
    return MLHelpers::getConfig<ConfiguredMetricTolerances, "clinical.StagingPlanMetric">();
}

JawSnapshot takeJawSnapshot( const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType )
{
    JawSnapshot snapshot;
    if ( !jawPair )
    {
        return snapshot;
    }

    const auto teeth = DataModel::getTeeth( jawPair, jawType, DataModel::ExactToothType::Any );
    for ( auto it = teeth.begin(); it != teeth.end(); ++it )
    {
        snapshot.stagesByTooth.emplace( ( *it ).id(), ( *it ).value()->getStages() );
    }
    snapshot.ipr = jawPair->getIPR();
    snapshot.finalStage = DataModel::lastStageOf( jawType );
    return snapshot;
}

void restoreJaw( const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, const JawSnapshot& snapshot )
{
    if ( !jawPair )
    {
        return;
    }

    for ( const auto& [toothId, stages] : snapshot.stagesByTooth )
    {
        if ( const auto tooth = DataModel::getTooth( jawPair, toothId ) )
        {
            tooth->getStages() = stages;
        }
    }
    jawPair->setIPR( snapshot.ipr );
    setJawFinalStage( jawType, snapshot.finalStage );
}

void setJawFinalStage( JawType jawType, int finalStageIndex )
{
    if ( const auto res =
             DataModel::StageController::instance().setFinal( DataModel::StageID{ finalStageIndex }, jawType );
         !res )
    {
        Logs::error( "{}", res.error() );
    }
}

CollisionSummary summarize( const std::vector<StagingCollisions::StageCollision>& collisions )
{
    CollisionSummary summary;
    std::set<ToothID> problemTeeth;
    for ( const auto& collision : collisions )
    {
        problemTeeth.insert( collision.toothPair.toothId );
        problemTeeth.insert( collision.toothPair.nextToothId );
        summary.maxDepth = std::max( summary.maxDepth, collision.depth );
        summary.totalDepth += collision.depth;
    }
    summary.problemTeeth = static_cast<int>( problemTeeth.size() );
    return summary;
}

bool isBetter( const CollisionSummary& after, const CollisionSummary& before )
{
    if ( after.problemTeeth != before.problemTeeth )
    {
        return after.problemTeeth < before.problemTeeth;
    }
    if ( std::abs( after.maxDepth - before.maxDepth ) > tolerances().depthEpsilon )
    {
        return after.maxDepth < before.maxDepth;
    }
    return after.totalDepth < before.totalDepth - tolerances().totalDepthEpsilon;
}

bool isAcceptable( const CollisionSummary& after, const CollisionSummary& start )
{
    return after.problemTeeth <= start.problemTeeth && after.maxDepth <= start.maxDepth + tolerances().depthEpsilon;
}

bool movesTeethOrDepth( const CollisionSummary& after, const CollisionSummary& before )
{
    return after.problemTeeth < before.problemTeeth || after.maxDepth < before.maxDepth - tolerances().depthEpsilon;
}

std::string toString( const CollisionSummary& summary )
{
    return fmt::format(
        "{} teeth, {:.3f} mm deepest, {:.3f} mm total", summary.problemTeeth, summary.maxDepth, summary.totalDepth );
}

CollisionSummary measureJaw(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, StagingCollisions::ContactCache* cache )
{
    StagingCollisions::DetectParams detectParams;
    detectParams.jawType = jawType;
    return summarize( StagingCollisions::detectStageCollisions( jawPair, detectParams, cache ) );
}

MR::Vector3f crownCenter( const std::shared_ptr<DataModel::Tooth>& tooth, const MR::AffineXf3f& xf )
{
    const MR::MeshPart crown = TeethContacts::getToothIPMeasurablePart( *tooth, true );
    return crown.mesh.computeBoundingBox( crown.region, &xf ).center();
}

MR::Vector3f crownCenterAtStage( const std::shared_ptr<DataModel::Tooth>& tooth, int stage )
{
    return crownCenter( tooth, DataModel::calcToothStageTransform( tooth, stage ) );
}

CrownPushes crownPushes(
    const MR::Vector3f& toothCenterBefore, const MR::Vector3f& toothCenterAfter, const MR::Vector3f& nextCenterBefore,
    const MR::Vector3f& nextCenterAfter )
{
    const MR::Vector3f towardsNext = ( nextCenterAfter - toothCenterAfter ).normalized();
    return CrownPushes{
        MR::dot( toothCenterAfter - toothCenterBefore, towardsNext ),
        MR::dot( nextCenterAfter - nextCenterBefore, -towardsNext ) };
}

std::vector<JawType> jawsOf( JawType jawType )
{
    if ( jawType == JawType::Unknown )
    {
        return { JawType::Upper, JawType::Lower };
    }
    return { jawType };
}

void collapseWaits( DataModel::ToothStages& stages, DataModel::StagingKeyPointOrigin origin )
{
    std::vector<int> redundant;
    auto kept = stages.begin();
    if ( kept == stages.end() )
    {
        return;
    }
    for ( auto current = std::next( kept ); current != stages.end(); ++current )
    {
        const auto next = std::next( current );
        // the first and the last of a run stay: they are where the wait begins and ends
        const bool insideARun = next != stages.end() && current->second.origin == origin &&
            XfUtils::closeEnough( kept->second.xf, current->second.xf, DataModel::ToothStages::COMBINED_XF_EPSILON ) &&
            XfUtils::closeEnough( current->second.xf, next->second.xf, DataModel::ToothStages::COMBINED_XF_EPSILON );
        if ( insideARun )
        {
            redundant.push_back( current->first );
        }
        else
        {
            kept = current;
        }
    }
    for ( const int stage : redundant )
    {
        stages.removeKeyPoint( stage );
    }
}

void dropKeyPointsOf(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType,
    std::initializer_list<DataModel::StagingKeyPointOrigin> origins )
{
    const auto teeth = DataModel::getTeeth( jawPair, jawType, DataModel::ExactToothType::Any );
    for ( auto it = teeth.begin(); it != teeth.end(); ++it )
    {
        DataModel::ToothStages& stages = ( *it ).value()->getStages();
        std::vector<int> stagesToDrop;
        for ( const auto& [stage, keyPoint] : stages )
        {
            if ( std::find( origins.begin(), origins.end(), keyPoint.origin ) != origins.end() )
            {
                stagesToDrop.push_back( stage );
            }
        }
        for ( const int stage : stagesToDrop )
        {
            stages.removeKeyPoint( stage );
        }
    }
}

} // namespace StagingPlanState
