#pragma once

#include "exports.h"

#include "StagingCollisions.h"

#include "DataModel/ToothStages.h"

#include <initializer_list>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// What a search that rewrites staging needs: to look at a plan, judge it by the shared metric, and put it back.
namespace StagingPlanState
{

// Everything a run may change on one jaw.
struct JawSnapshot
{
    std::unordered_map<ToothID, DataModel::ToothStages> stagesByTooth;
    std::map<DataModel::ToothPairId, std::map<int, float>> ipr;
    int finalStage = 0;
};

DENTALGEOMETRY_API JawSnapshot takeJawSnapshot( const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType );

DENTALGEOMETRY_API void restoreJaw(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, const JawSnapshot& snapshot );

DENTALGEOMETRY_API void setJawFinalStage( JawType jawType, int finalStageIndex );

// How bad a jaw is: the teeth are what a doctor counts, the depths tell apart states with the same teeth.
struct CollisionSummary
{
    int problemTeeth = 0; // teeth taking part in at least one collision anywhere in the plan
    float maxDepth = 0.f; // deepest overlap, mm
    float totalDepth = 0.f; // all the overlaps added up, a tie-breaker only
};

// True when @p after is the state to keep: fewer teeth, else a shallower worst overlap, else a real gain on the total.
DENTALGEOMETRY_API bool isBetter( const CollisionSummary& after, const CollisionSummary& before );

// True when @p after may be handed back: it took no tooth into a collision and made no overlap deeper than @p start.
DENTALGEOMETRY_API bool isAcceptable( const CollisionSummary& after, const CollisionSummary& start );

// True when @p after differs from @p before in the two numbers a doctor sees: a real step, not a hairline one.
DENTALGEOMETRY_API bool movesTeethOrDepth( const CollisionSummary& after, const CollisionSummary& before );

DENTALGEOMETRY_API CollisionSummary summarize( const std::vector<StagingCollisions::StageCollision>& collisions );

// How a jaw reads in a log, so both searches say it the same way.
DENTALGEOMETRY_API std::string toString( const CollisionSummary& summary );

// Detects and summarizes the jaw's collisions; @p cache, when given, is where measured contacts are kept.
DENTALGEOMETRY_API CollisionSummary measureJaw(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType,
    StagingCollisions::ContactCache* cache = nullptr );

// Rotation can hide a good part of a tooth's motion, so which tooth pushes which is read off the crown alone.
DENTALGEOMETRY_API MR::Vector3f crownCenter( const std::shared_ptr<DataModel::Tooth>& tooth, const MR::AffineXf3f& xf );

DENTALGEOMETRY_API MR::Vector3f crownCenterAtStage( const std::shared_ptr<DataModel::Tooth>& tooth, int stage );

// How far each crown of a neighbouring pair steps towards the other, along the axis between the crowns after the step.
struct CrownPushes
{
    float tooth = 0.f;
    float nextTooth = 0.f;
};

DENTALGEOMETRY_API CrownPushes crownPushes(
    const MR::Vector3f& toothCenterBefore, const MR::Vector3f& toothCenterAfter, const MR::Vector3f& nextCenterBefore,
    const MR::Vector3f& nextCenterAfter );

// The jaws a run on @p jawType works on: both of them for Unknown.
DENTALGEOMETRY_API std::vector<JawType> jawsOf( JawType jawType );

// Drops the key points of @p origin inside a run of equal poses, so that a wait is one section of the table, not
// several.
DENTALGEOMETRY_API void collapseWaits( DataModel::ToothStages& stages, DataModel::StagingKeyPointOrigin origin );

// Drops the key points the given algorithms placed, so a second run starts from the plan the strategy produced.
DENTALGEOMETRY_API void dropKeyPointsOf(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType,
    std::initializer_list<DataModel::StagingKeyPointOrigin> origins );

} // namespace StagingPlanState
