#pragma once
#include "exports.h"

#include "DentalBitset.h"
#include "DentalContainer.h"
#include "StageAndJaw.h"
#include "Tooth.h"
#include "ToothId.h"
#include "ToothStages.h"
#include "TreatmentPlanStrategy.h"
#include "XfExtractor.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMeshFwd.h"

#include <memory>
#include <optional>
#include <string>

namespace DataModel
{
class JawPair;
class Stages;
class Tooth;
} // namespace DataModel

namespace DataModel
{

struct ToothTransformDelta
{
    XfUtils::TransformValuesNamed transforms;
    AngleType minRotationAngle;
};

// Index of the last stage of `jawType`; JawType::Unknown - of the longest jaw.
DATAMODEL_API int lastStageOf( JawType jawType );

// True if the jaw is not treated anymore on this stage: its plan ended before the other jaw's.
DATAMODEL_API bool isPassiveStage( const StageAndJaw& stageAndJaw );

DATAMODEL_API ToothTransformDelta getToothTransformDelta(
    const std::shared_ptr<DataModel::Tooth>& tooth, const MR::AffineXf3f& fromXf, const MR::AffineXf3f& toXf );
DATAMODEL_API ToothTransformDelta getToothTransformDelta(
    const std::shared_ptr<DataModel::Tooth>& tooth, const int fromStage, const int toStage,
    DataModel::ToothMotionType motionType = DataModel::ToothMotionType::All );

DATAMODEL_API void insertEmptyStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& teethIds, const int emptyStageIndex );
DATAMODEL_API void removeStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int stageIndexToRemove,
    JawType jawType = JawType::Unknown );
// Inserts stage `stageIndex` (a no-op outside the plan) into every tooth of the jaw, moving its IPR and all later
// IPR with it. The StageController keeps the old plan length: refresh it with `DataModel::initStageController`.
DATAMODEL_API void extendPlanByStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, const int stageIndex );
DATAMODEL_API void moveFinalStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& teethIds, const int newFinalStageIndex );

// insert two keypoints witn no tooth movement between them
DATAMODEL_API void insertKeyPointsWithNoMovement(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& teethIds, const int stageIndex );

DATAMODEL_API void resetToothStages(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const bool sendSignal = true );
DATAMODEL_API void resetTeethStages(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& tids, const bool sendSignal = true );

// Returns transform difference between malloclusion and ideal stage of tooth
DATAMODEL_API ToothTransformDelta
getToothTransformDeltaInitialToFinal( const std::shared_ptr<DataModel::Tooth>& tooth );

using StageNumberRequirements = std::array<float, 7>;

// Returns results of division of transforms to stage restrictions
DATAMODEL_API StageNumberRequirements findStageNumberRequirementsForTransforms(
    const ToothTransformDelta& transformDelta, const DataModel::ClinicalRestriction& restriction );

// Returns results of division of transforms delta to stage restrictions
DATAMODEL_API float findStageNumberRequirementBetweenToothTransforms(
    const std::shared_ptr<DataModel::Tooth>& tooth, const MR::AffineXf3f& fromXf, const MR::AffineXf3f& toXf,
    const DataModel::ClinicalRestriction& restriction,
    DataModel::ToothMotionType motionType = DataModel::ToothMotionType::All );

// Returns required number of stages between malloclusion and ideal
DATAMODEL_API float findStageNumberRequirementForTooth(
    const std::shared_ptr<DataModel::Tooth>& tooth, const DataModel::ClinicalRestriction& restriction );

// Returns required number of stages between malloclusion and ideal
DATAMODEL_API float findStageNumberRequirementForTeeth(
    const std::shared_ptr<DataModel::JawPair>& jawPair,
    const DentalContainer<DataModel::ClinicalRestriction>& restrictions, const JawType jawType = JawType::Unknown );

DATAMODEL_API float findRequiredStageNumberForMotionType(
    const StageNumberRequirements& requirements, DataModel::ToothMotionType motionType );

// Fills first stages malloclusion->ideal with maximal transforms under stage limits;
// last stages become interpolated and equal to single transforms.
DATAMODEL_API void fillFirstEnforcedStagesFromMalloclusionToIdeal(
    const DentalContainer<DataModel::ClinicalRestriction>& stageRestrictions,
    const JawType jawType = JawType::Unknown );

// Removes all stages between malloclusion and ideal, then adds N empty stages (N = max required by
// the stage transform limits) so every interpolated stage transform stays under the limit.
DATAMODEL_API void fillEmptyStagesFromMalloclusionToIdeal(
    const DentalContainer<DataModel::ClinicalRestriction>& stageRestrictions,
    const JawType jawType = JawType::Unknown );

/// Rebuilds stage slots between initial and final; sets \p strategyName on each tooth (default: average-speed).
DATAMODEL_API void fillEmptyStagesFromInitialToFinal(
    const std::shared_ptr<DataModel::JawPair>& jawPair, int innerStagesCount, JawType jawType = JawType::Unknown,
    const std::string& strategyName = DataModel::ToothStages::AVERAGE_SPEED_STRATEGY_NAME );

// starting from stageNumber till the final position reapply all movement filters
DATAMODEL_API void reapplyMovementFiltersForAllFollowingStages(
    std::shared_ptr<DataModel::Tooth> tooth, int stageNumber );

DATAMODEL_API void printStagesTransforms( const DataModel::ToothStages& stages );

DATAMODEL_API bool moveToothFinalStage( const std::shared_ptr<DataModel::Tooth>& tooth, const int stageTarget );

/// Same 0-based index rules as keys in `applyStagingFromJson` (`Stage_01` -> 0, plain `"0"` -> 0, etc.).
DATAMODEL_API std::optional<int> parseStagingStageKeyToIndex( const std::string& stageKey );

/// Parses JSON and applies per-tooth staging, computing the max final stage index per arch (Upper 1-16 vs Lower
/// 17-32). An empty/trivial revision (no tooth has Stage_01) resets staging so final equals initial. Tooth keys:
/// universal 1-32 (preferred) or FDI outside that range; per-stage keys `Stage_01`.. (1-based) or plain `"0","1"`.
DATAMODEL_API MR::Expected<void> applyStagingFromJson(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const Json::Value& json, JawType jawType = JawType::Unknown,
    const std::string& fillStagesStrategy = DataModel::ToothStages::AVERAGE_SPEED_STRATEGY_NAME );

/// Serializes an AffineXf3f into the "MeshLib Transform" JSON shape (`{ Name, UniformScale, XF: { A, b } }`) read by
/// `applyStagingFromJson`, always writing both `A` and `b` explicitly so it round-trips through ML exporters.
DATAMODEL_API Json::Value meshLibTransformJsonFromAffineXf( const MR::AffineXf3f& xf );

/// `meshLibTransformJsonFromAffineXf` specialized for the identity transform (always non-null `XF.A` + zero `XF.b`).
DATAMODEL_API Json::Value makeIdentityMeshLibTransformJson();

/// Serializes the per-tooth staging of @p jawPair to JSON keyed by zero-padded Universal id, each tooth being
/// `{ Strategy, Stages: { Stage_01: <MeshLib Transform + Type>, ... } }` (inverse of `applyStagingFromJson`). Only
/// teeth present at @p presenceStageIndex are included (pass `INT_MAX` for present-at-final excluding Extracted).
/// @param keyPointsOnly true (default): emit only stored key points; false: emit every stage, forward-filling
///        non-key-point stages with the previous key point (no genuine interpolation).
/// @param toMlBasisXf if non-null, each stage transform is conjugated into the ML-model basis (SI-app exports).
DATAMODEL_API Json::Value stagingToMeshLibJson(
    const std::shared_ptr<DataModel::JawPair>& jawPair, int presenceStageIndex, bool keyPointsOnly = true,
    const MR::AffineXf3f* toMlBasisXf = nullptr );

// the stages of a tooth and the transforms they give
DATAMODEL_API int getActiveStageIndex();
// Latest final stage over teeth of jaw (Unknown - both jaws)
DATAMODEL_API int getTeethFinalStageIndex( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API int getTeethStagesCount( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
// Aligners of jaw: one for each stage past the initial one
DATAMODEL_API int getAlignersCount( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API MR::AffineXf3f calcToothStageTransform(
    const std::shared_ptr<Tooth>& tooth, const int stageIndex, ToothMotionType motionType = ToothMotionType::All );
DATAMODEL_API MR::AffineXf3f calcToothStageTransform(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex );
DATAMODEL_API DentalContainer<MR::AffineXf3f> calcTeethStageTransform(
    const std::shared_ptr<JawPair>& jawPair, const int stageIndex, const JawType jawType = JawType::Unknown,
    ExactToothType toothType = ExactToothType::Tooth );
DATAMODEL_API MR::AffineXf3f calcToothStageGlobalTransform(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex, const bool withVirtualBiteJump );
DATAMODEL_API MR::AffineXf3f calcToothStageWorldTransform(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex, const bool withVirtualBiteJump );
DATAMODEL_API MR::AffineXf3f calcToothActiveTransform( const ToothID tid );
// The stage keyframes of the teeth, or without a stage where the tooth objects stand now, a drag included.
DATAMODEL_API DentalContainer<MR::AffineXf3f> calcTeethStageOrCurrentTransforms(
    const std::shared_ptr<JawPair>& jawPair, const DentalBitset& index, const std::optional<int> stageIndex );
DATAMODEL_API void applyToothStageTransform( const std::shared_ptr<Tooth>& tooth, const int stageIndex );
DATAMODEL_API bool applyToothStageTransform(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex );
DATAMODEL_API void setToothStageTransform(
    const std::shared_ptr<Tooth>& tooth, const int stageIndex, const MR::AffineXf3f& transform );
DATAMODEL_API void setToothStageTransform(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex, const MR::AffineXf3f& transform );
DATAMODEL_API void addToothStage(
    const std::shared_ptr<Tooth>& tooth, const int stageIndex, const MR::AffineXf3f& transform,
    StagingKeyPointType type, MovementFilter filter = MovementFilter{},
    ToothMotionType motionType = ToothMotionType::All, StagingKeyPointOrigin origin = StagingKeyPointOrigin::Unknown );
DATAMODEL_API bool isToothStageExists(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex );
DATAMODEL_API ToothStages getToothStagesForMotionType( std::shared_ptr<Tooth> tooth, ToothMotionType motionType );
DATAMODEL_API std::pair<ToothStages, ToothStages> splitStages( const std::shared_ptr<Tooth>& tooth );
DATAMODEL_API ToothStages mergeToothStages(
    const std::shared_ptr<Tooth>& tooth, const ToothStages& translationStages, const ToothStages& rotationStages );

} // namespace DataModel
