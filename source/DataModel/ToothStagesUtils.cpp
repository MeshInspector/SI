#include "ToothStagesUtils.h"

#include "DataModelUtils.h"
#include "DentalContainer.h"
#include "Event.h"
#include "StageController.h"
#include "TeethIPRUtils.h"
#include "TeethTransforms.h"
#include "Tooth.h"

#include "Geometry/XfUtils.h"

#include "Utils/JsonReflections.h"
#include "Utils/Logs.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRSerializer.h"

#include "tbb/parallel_for_each.h"

namespace
{

DataModel::StagingKeyPoint doctorKeyPoint( const MR::AffineXf3f& xf )
{
    return DataModel::StagingKeyPoint::withOrigin( xf, DataModel::StagingKeyPointOrigin::Doctor );
}

DataModel::StagingKeyPoint strategyKeyPoint( const MR::AffineXf3f& xf )
{
    return DataModel::StagingKeyPoint::withOrigin( xf, DataModel::StagingKeyPointOrigin::Strategy );
}

DataModel::StagingKeyPoint importedKeyPoint( const MR::AffineXf3f& xf )
{
    return DataModel::StagingKeyPoint::withOrigin( xf, DataModel::StagingKeyPointOrigin::Import );
}

} // namespace

namespace DataModel
{

int lastStageOf( const JawType jawType )
{
    return DataModel::StageController::instance().getFinal( jawType ).index;
}

bool isPassiveStage( const StageAndJaw& stageAndJaw )
{
    return stageAndJaw.stageIndex > lastStageOf( stageAndJaw.jawType );
}

ToothTransformDelta getToothTransformDelta(
    const std::shared_ptr<DataModel::Tooth>& tooth, const MR::AffineXf3f& fromXf, const MR::AffineXf3f& toXf )
{
    const auto deltaTransform =
        XfUtils::getDeltaXfValuesInReferenceBasis( tooth->getBasis(), toXf, fromXf, tooth->getToothID() );
    const float minRotationAngle = XfUtils::findMinRotationAngle( tooth->getBasis(), toXf, fromXf );
    return { deltaTransform, minRotationAngle };
}

ToothTransformDelta getToothTransformDelta(
    const std::shared_ptr<DataModel::Tooth>& tooth, const int fromStage, const int toStage,
    DataModel::ToothMotionType motionType /* = DataModel::ToothMotionType::Combined */ )
{
    const auto fromXf = DataModel::calcToothStageTransform( tooth, fromStage, motionType );
    const auto toXf = DataModel::calcToothStageTransform( tooth, toStage, motionType );
    return getToothTransformDelta( tooth, fromXf, toXf );
}

void insertEmptyStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& teethIds, const int emptyStageindex )
{
    tbb::parallel_for_each(
        teethIds.begin(), teethIds.end(),
        [jawPair, emptyStageindex]( const auto& toothId )
        {
            if ( const auto tooth = DataModel::getTooth( jawPair, toothId ) )
            {
                auto& stages = tooth->getStages();
                stages.insert( emptyStageindex );
            }
        } );
}

void removeStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int stageIndexToRemove,
    JawType jawType /* = JawType::Unknown */ )
{
    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    tbb::parallel_for_each(
        teeth.begin(), teeth.end(),
        [stageIndexToRemove]( const auto& toothIt )
        {
            auto& stages = ( *toothIt )->getStages();
            if ( stageIndexToRemove != stages.getFinalStageIndex() )
                stages.remove( stageIndexToRemove );
        } );
}

void extendPlanByStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const int stageIndex )
{
    // stage 0 is the initial model: inserting there would shift the initial key point off it and break the plan
    if ( !jawPair || stageIndex <= 0 )
        return;

    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair, jawType ) )
        tooth->getStages().insert( stageIndex );

    // IPR is keyed by stage, so without this the values would stay behind and be applied a stage too early
    TeethIPRUtils::shiftTeethIPR( *jawPair, jawType, stageIndex, 1 );
}

void moveFinalStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& teethIds, const int newFinalStageIndex )
{
    tbb::parallel_for_each(
        teethIds.begin(), teethIds.end(),
        [jawPair, newFinalStageIndex]( const auto toothId )
        {
            if ( const auto tooth = DataModel::getTooth( jawPair, toothId ) )
                moveToothFinalStage( tooth, newFinalStageIndex );
        } );
}

void insertKeyPointsWithNoMovement(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& teethIds, const int stageIndex )
{
    tbb::parallel_for_each(
        teethIds.begin(), teethIds.end(),
        [jawPair, stageIndex]( const auto toothId )
        {
            const auto tooth = DataModel::getTooth( jawPair, toothId );
            if ( !tooth )
                return;

            DataModel::ToothStages& stages = tooth->getStages();

            MR::AffineXf3f keyPrevPointXf;
            if ( stageIndex == stages.getInitialStageIndex() )
                keyPrevPointXf = stages.getInitialXf();
            else if ( stages.hasKeyPoint( stageIndex - 1 ) )
                keyPrevPointXf = stages.getKeyPoint( stageIndex - 1 ).xf;
            else
            {
                const auto& [prev, _] = stages.getClosestKeyPoints( stageIndex - 1 );
                keyPrevPointXf = prev.value()->second.xf;
            }

            MR::AffineXf3f keyPointXf;
            if ( stages.hasKeyPoint( stageIndex ) )
            {
                keyPointXf = stages.getKeyPoint( stageIndex ).xf;
            }
            else
            {
                keyPointXf = DataModel::calcToothStageTransform( jawPair, tooth->getToothID(), stageIndex );
            }

            const bool motion =
                !XfUtils::closeEnough( keyPrevPointXf, keyPointXf, DataModel::ToothStages::COMBINED_XF_EPSILON );

            if ( stageIndex < stages.getFinalStageIndex() )
            {
                // insert keypoint at stageIndex if was movement
                if ( motion && !stages.hasKeyPoint( stageIndex ) )
                    stages.setKeyPoint( stageIndex, doctorKeyPoint( keyPointXf ) );

                // insert empty stage and shift all following keypoints
                stages.insert( stageIndex + 1 );

                if ( !motion && stages.hasKeyPoint( stageIndex ) )
                    stages.moveKeyPoint( stageIndex, stageIndex + 1 );
                else
                    // insert keypoint at stageIndex + 1 with the same xf
                    stages.setKeyPoint( stageIndex + 1, doctorKeyPoint( keyPointXf ) );
            }
            else
            {
                Logs::warn(
                    "Final stage number: {} for tooth {} less or equal than required: {}", stages.getFinalStageIndex(),
                    tooth->getToothID().fdi(), stageIndex );
            }
        } );
}

void resetToothStages( const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const bool sendSignal )
{
    const auto tooth = DataModel::getTooth( jawPair, tid );
    if ( !tooth )
        return; // tooth id may be absent (e.g. after re-numbering in Segmentation); nothing to reset
    auto& stages = tooth->getStages();
    stages.setFinalXf( stages.getInitialXf() );
    stages.initStages();
    if ( sendSignal )
        DataModel::signal()( Event::Type::TeethStagingChanged );
}

void resetTeethStages(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& tids, const bool sendSignal )
{
    for ( const auto tid : tids )
        resetToothStages( jawPair, tid, false );

    if ( sendSignal )
        DataModel::signal()( Event::Type::TeethStagingChanged );
}

ToothTransformDelta getToothTransformDeltaInitialToFinal( const std::shared_ptr<DataModel::Tooth>& tooth )
{
    const auto& fromXf = tooth->getStages().getInitialXf();
    const auto& toXf = tooth->getStages().getFinalXf();
    return getToothTransformDelta( tooth, fromXf, toXf );
}

StageNumberRequirements findStageNumberRequirementsForTransforms(
    const ToothTransformDelta& transformDelta, const DataModel::ClinicalRestriction& restriction )
{
    std::array<float, 7> stageNumberRequirements = {};

    static const auto findStageNumber = []( const float value, const float minNegativeValue,
                                            const float maxPosititveValue ) -> float
    {
        // we want to round the stages number down in case of small deviations so instead of 4.00001 we have 4 stages.
        // But at the same time bigger deviations, like 4.10001, we do not want to round down
        float smallShift = std::copysignf( 1.e-5f, value );
        float shiftedValue = value - smallShift;
        return value < 0.0f ? shiftedValue / minNegativeValue : shiftedValue / maxPosititveValue;
    };

    stageNumberRequirements[0] = findStageNumber(
        transformDelta.transforms.inclination.degrees(), restriction.negativeLimits.inclination.degrees(),
        restriction.positiveLimits.inclination.degrees() );
    stageNumberRequirements[1] = findStageNumber(
        transformDelta.transforms.angulation.degrees(), restriction.negativeLimits.angulation.degrees(),
        restriction.positiveLimits.angulation.degrees() );
    stageNumberRequirements[2] = findStageNumber(
        transformDelta.transforms.rotation.degrees(), restriction.negativeLimits.rotation.degrees(),
        restriction.positiveLimits.rotation.degrees() );
    stageNumberRequirements[3] = findStageNumber(
        transformDelta.transforms.mesial.mm(), restriction.negativeLimits.mesial.mm(),
        restriction.positiveLimits.mesial.mm() );
    stageNumberRequirements[4] = findStageNumber(
        transformDelta.transforms.buccal.mm(), restriction.negativeLimits.buccal.mm(),
        restriction.positiveLimits.buccal.mm() );
    stageNumberRequirements[5] = findStageNumber(
        transformDelta.transforms.occlusal.mm(), restriction.negativeLimits.occlusal.mm(),
        restriction.positiveLimits.occlusal.mm() );
    stageNumberRequirements[6] = findStageNumber(
        transformDelta.minRotationAngle, -restriction.maxAngle.degrees(), restriction.maxAngle.degrees() );

    return stageNumberRequirements;
}

float findStageNumberRequirementBetweenToothTransforms(
    const std::shared_ptr<DataModel::Tooth>& tooth, const MR::AffineXf3f& fromXf, const MR::AffineXf3f& toXf,
    const DataModel::ClinicalRestriction& restriction,
    DataModel::ToothMotionType motionType /* = DataModel::ToothMotionType::All */ )
{
    const DataModel::ToothTransformDelta toothTransformDelta = DataModel::getToothTransformDelta( tooth, fromXf, toXf );
    const auto stageNumberRequirements =
        DataModel::findStageNumberRequirementsForTransforms( toothTransformDelta, restriction );
    const float requiredStagesNumber =
        DataModel::findRequiredStageNumberForMotionType( stageNumberRequirements, motionType );
    return requiredStagesNumber;
}

float findStageNumberRequirementForTooth(
    const std::shared_ptr<DataModel::Tooth>& tooth, const DataModel::ClinicalRestriction& restriction )
{
    const ToothTransformDelta toothTransformDelta = getToothTransformDeltaInitialToFinal( tooth );
    const auto stageNumberRequirements = findStageNumberRequirementsForTransforms( toothTransformDelta, restriction );

    return float( *std::max_element( stageNumberRequirements.begin(), stageNumberRequirements.end() ) );
}

float findStageNumberRequirementForTeeth(
    const std::shared_ptr<DataModel::JawPair>& jawPair,
    const DentalContainer<DataModel::ClinicalRestriction>& restrictions,
    const JawType jawType /* = JawType::Unknown */ )
{
    float stagesCount = 0;
    for ( const auto& tooth : DataModel::getTeeth( jawPair, jawType ) )
    {
        const auto tid = tooth.id();
        if ( restrictions.index()[tid] )
        {
            stagesCount = std::max( stagesCount, findStageNumberRequirementForTooth( tooth, restrictions[tid] ) );
        }
    }
    return stagesCount;
}

float findRequiredStageNumberForMotionType(
    const StageNumberRequirements& requirements, DataModel::ToothMotionType motionType )
{
    switch ( motionType )
    {
    case DataModel::ToothMotionType::Translation:
        return *std::max_element( requirements.begin() + 3, requirements.begin() + 6 );
    case DataModel::ToothMotionType::Rotation:
        return *std::max_element( requirements.begin(), requirements.begin() + 3 );
    case DataModel::ToothMotionType::All:
    default:
        return *std::max_element( requirements.begin(), requirements.end() );
    }
}

void fillEmptyStagesFromInitialToFinal(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int innerStagesCount, const JawType jawType,
    const std::string& strategyName )
{
    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    tbb::parallel_for_each(
        teeth.begin(), teeth.end(),
        [innerStagesCount, strategyName]( const auto& toothIt )
        {
            auto& stages = ( *toothIt )->getStages();
            stages.initStages();
            for ( int i = 0; i < innerStagesCount; ++i )
            {
                stages.insert( 1 );
            }
            stages.setStrategy( strategyName );
        } );
}

void enforceFirstStagesFromInitialToIFinal(
    const std::shared_ptr<DataModel::JawPair>& jawPair,
    const DentalContainer<DataModel::ClinicalRestriction>& restrictions, const JawType jawType = JawType::Unknown )
{
    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    tbb::parallel_for_each(
        teeth.begin(), teeth.end(),
        [&restrictions]( const auto& toothIt )
        {
            const auto tid = toothIt.id();
            auto& stages = ( *toothIt )->getStages();
            const int finalStageIndex = stages.getFinalStageIndex();

            const float relation = findStageNumberRequirementForTooth( toothIt, restrictions[tid] );
            // 1 null null null null null null null 4.5 // random middle stages, max stage step is 1 (first is
            // malloclusion, last is ideal)
            const int lastMovementStage = static_cast<int>( std::ceil( relation ) );
            if ( lastMovementStage < finalStageIndex && stages.getFinalXf() != stages.getInitialXf() )
            {
                stages.setKeyPoint( lastMovementStage, strategyKeyPoint( stages.getFinalXf() ) );
            }
            // 1 null null null 4.5 null null null null // first middle stages filled with max stage step
            stages.setStrategy( DataModel::ToothStages::MAX_SPEED_STRATEGY_NAME );
        } );
}

void fillFirstEnforcedStagesFromMalloclusionToIdeal(
    const DentalContainer<DataModel::ClinicalRestriction>& stageRestrictions,
    const JawType jawType /* = JawType::Unknown */ )
{
    const auto jawPair = DataModel::getActiveJawPair();
    assert( jawPair );
    if ( !jawPair )
    {
        Logs::error( "Failed to find jaw pair for enforced stage creation" );
        return;
    }
    (void)DataModel::StageController::instance().switchTo(
        DataModel::StageController::instance().getInitial() ); // TODO: process potential error
    const int stagesCount =
        static_cast<int>( findStageNumberRequirementForTeeth( jawPair, stageRestrictions, jawType ) );
    fillEmptyStagesFromInitialToFinal( jawPair, stagesCount );
    enforceFirstStagesFromInitialToIFinal( jawPair, stageRestrictions, jawType );
    initStageController( jawPair );
}

void fillEmptyStagesFromMalloclusionToIdeal(
    const DentalContainer<DataModel::ClinicalRestriction>& stageRestrictions,
    const JawType jawType /* = JawType::Unknown */ )
{
    const auto jawPair = DataModel::getActiveJawPair();
    assert( jawPair );
    if ( !jawPair )
    {
        Logs::error( "Failed to find jaw pair for empty stage creation" );
        return;
    }
    (void)DataModel::StageController::instance().switchTo(
        DataModel::StageController::instance().getInitial() ); // TODO: process potential error
    const int stagesCount =
        static_cast<int>( findStageNumberRequirementForTeeth( jawPair, stageRestrictions, jawType ) );
    fillEmptyStagesFromInitialToFinal( jawPair, stagesCount, jawType );
    initStageController( jawPair );
}

void reapplyMovementFiltersForAllFollowingStages( std::shared_ptr<DataModel::Tooth> tooth, int stageNumber )
{
    for ( const auto& keyPoint : tooth->getStages() )
    {
        if ( keyPoint.first >= stageNumber && keyPoint.second.type != DataModel::StagingKeyPointType::Final )
        {
            const auto [_, maybeNextKeyPoint] = tooth->getStages().getClosestKeyPoints( keyPoint.first );

            if ( maybeNextKeyPoint.has_value() &&
                 maybeNextKeyPoint.value()->second.type != DataModel::StagingKeyPointType::Final )
            {
                const auto nextKeyPoint = *maybeNextKeyPoint.value();
                auto deltaBetweenKeypoints = TeethTransforms::getToothDeltaTransformBetweenKeypoints(
                    tooth, keyPoint.first, nextKeyPoint.first );
                deltaBetweenKeypoints =
                    TeethTransforms::applyMovementFilter( deltaBetweenKeypoints, nextKeyPoint.second.movementFilter );
                TeethTransforms::setToothDeltaTransformBetweenKeypoints(
                    tooth, keyPoint.first, nextKeyPoint.first, deltaBetweenKeypoints );
            }
        }
    }
}

void printStagesTransforms( const DataModel::ToothStages& stages )
{
    for ( auto stageIt = stages.begin(); stageIt != stages.end(); stageIt++ )
    {
        Logs::info(
            "Stage {}, type: {}, motion type: {} ", stageIt->first, int( stageIt->second.type ),
            int( stageIt->second.motionType ) );
        const DataModel::StagingKeyPoint& stageData = stageIt->second;

        const auto& A = stageData.xf.A;
        const auto& b = stageData.xf.b;

        Logs::info( "{} {} {}, {}", A.x[0], A.x[1], A.x[2], b.x );
        Logs::info( "{} {} {}, {}", A.y[0], A.y[1], A.y[2], b.y );
        Logs::info( "{} {} {}, {}", A.z[0], A.z[1], A.z[2], b.z );
    }
}

bool moveToothFinalStage( const std::shared_ptr<DataModel::Tooth>& tooth, const int stageTarget )
{
    auto& stages = tooth->getStages();
    return stages.moveKeyPoint( stages.getFinalStageIndex(), stageTarget );
}

/// Same JSON layout as MR::serializeToJson( xf, root["XF"] ) - see LibraryEditorPlugin tooth XF load.
static std::optional<MR::AffineXf3f> deserializeAffineXfFromJson( const Json::Value& xfJson )
{
    if ( !xfJson.isObject() )
        return std::nullopt;
    MR::AffineXf3f xf;
    try
    {
        MR::deserializeFromJson( xfJson, xf );
        return xf;
    }
    catch ( ... )
    {
        return std::nullopt;
    }
}

static std::optional<MR::AffineXf3f> parseTransformFromJson( const Json::Value& json )
{
    if ( json.isNull() || !json.isObject() )
        return std::nullopt;

    // MeshLib Transform: { "Name", "UniformScale", "XF": <AffineXf3f JSON> } - symmetric to serializeToJson( xf,
    // root["XF"] )
    if ( json.isMember( "XF" ) )
    {
        if ( auto xf = deserializeAffineXfFromJson( json["XF"] ) )
            return xf;
    }

    // Bare XF object (only A + b), without Name / UniformScale wrapper
    if ( json.isMember( "A" ) && json.isMember( "b" ) )
    {
        if ( auto xf = deserializeAffineXfFromJson( json ) )
            return xf;
    }

    // Try native MR / JsonReflection format (e.g. Xf from StagingKeyPoint)
    MR::AffineXf3f xf;
    try
    {
        MLHelpers::JsonReflection::deserializeObject( xf, json );
        return xf;
    }
    catch ( ... )
    {}
    return std::nullopt;
}

/// "Stage_01".."Stage_NN" are 1-based in the file, mapped to 0-based indices (Stage_01 -> initial).
/// Plain numeric keys "0","1",.. are taken as 0-based as-is.
std::optional<int> parseStagingStageKeyToIndex( const std::string& stageKey )
{
    if ( stageKey.empty() )
        return std::nullopt;

    std::string lower;
    lower.reserve( stageKey.size() );
    for ( unsigned char c : stageKey )
        lower.push_back( static_cast<char>( std::tolower( static_cast<unsigned char>( c ) ) ) );

    static constexpr const char* kStagePrefix = "stage_";
    static constexpr size_t kPrefixLen = 6; // strlen("stage_")
    if ( lower.size() > kPrefixLen && lower.compare( 0, kPrefixLen, kStagePrefix ) == 0 )
    {
        try
        {
            const int n = std::stoi( lower.substr( kPrefixLen ) );
            if ( n >= 1 )
                return n - 1;
        }
        catch ( ... )
        {}
        return std::nullopt;
    }

    try
    {
        const int v = std::stoi( stageKey );
        if ( v >= 0 )
            return v;
    }
    catch ( ... )
    {}
    return std::nullopt;
}

/// Per-jaw pipeline: max stage index is computed only among teeth in @p jawToothTransforms (one arch).
/// @p fillJawType must match tid.jawType() for every tooth in the map.
static MR::Expected<void> applyStagingFromJsonForJaw(
    const std::shared_ptr<DataModel::JawPair>& jawPair,
    std::map<ToothID, std::map<int, MR::AffineXf3f>> jawToothTransforms, const JawType fillJawType,
    const std::string& fillStagesStrategy )
{
    if ( jawToothTransforms.empty() )
        return {};

    int maxStageIndex = -1;
    for ( const auto& item : jawToothTransforms )
    {
        for ( const auto& [stageIdx, xf] : item.second )
            maxStageIndex = std::max( maxStageIndex, stageIdx );
    }

    if ( maxStageIndex < 0 )
        return MR::unexpected( "applyStagingFromJson: no valid staging data found in JSON" );

    // maxStageIndex == 0: only Stage_01 in file -> initial and final are the same transform.

    // Per-tooth: extend toward this jaw's maxStageIndex with the last known transform (fake trailing stages)
    for ( auto& item : jawToothTransforms )
    {
        auto& stagesMap = item.second;
        if ( stagesMap.empty() )
            continue;

        const int lastStageInData = stagesMap.rbegin()->first;
        const auto& lastXf = stagesMap.rbegin()->second;

        for ( int s = lastStageInData + 1; s <= maxStageIndex; ++s )
            stagesMap[s] = lastXf;
    }

    // Forward-fill gaps: missing intermediate stages get the same xf as the previous stage
    for ( auto& item : jawToothTransforms )
    {
        auto& stagesMap = item.second;
        MR::AffineXf3f carry = stagesMap[0];
        for ( int s = 0; s <= maxStageIndex; ++s )
        {
            const auto itS = stagesMap.find( s );
            if ( itS != stagesMap.end() )
                carry = itS->second;
            else
                stagesMap[s] = carry;
        }
    }

    const int innerStagesCount = maxStageIndex > 0 ? maxStageIndex - 1 : 0;
    // Reinitialize stage slots for every tooth on this arch (e.g. new revision + JSON: all teeth get same structure).
    fillEmptyStagesFromInitialToFinal( jawPair, innerStagesCount, fillJawType, fillStagesStrategy );

    for ( const auto& [tid, stagesMap] : jawToothTransforms )
    {
        const auto tooth = DataModel::getTooth( jawPair, tid );
        if ( !tooth )
            continue;

        auto& stages = tooth->getStages();

        const auto it0 = stagesMap.find( 0 );
        const auto itN = stagesMap.find( maxStageIndex );
        if ( it0 == stagesMap.end() || itN == stagesMap.end() )
            continue;

        const MR::AffineXf3f initialXf = it0->second;
        const MR::AffineXf3f finalXf = itN->second;

        stages.setInitialXf( initialXf );
        stages.setFinalXf( finalXf );

        // setKeyPoint creates the slot; setKeyPointXf would fatalError on the empty intermediate indices left
        // by fillEmptyStagesFromInitialToFinal (which only positions Initial/Final).
        for ( int s = 1; s < maxStageIndex; ++s )
            stages.setKeyPoint( s, importedKeyPoint( stagesMap.at( s ) ) );
    }

    return {};
}

MR::Expected<void> applyStagingFromJson(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const Json::Value& json, const JawType jawType,
    const std::string& fillStagesStrategy )
{
    // MeshLib JSON uses 1-based Stage_NN labels; Stage_01 -> index 0 in the temporary per-tooth map. Per arch,
    // fillEmptyStagesFromInitialToFinal fully reinits every tooth, then JSON xfs are applied only to those listed.

    if ( !json.isObject() )
        return MR::unexpected( "applyStagingFromJson: expected JSON object" );

    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    if ( teeth.empty() )
        return MR::unexpected( "applyStagingFromJson: no teeth found for specified jaw" );

    // --- Build per-tooth stage -> xf from JSON; jaw-wide max stage index computed below ---
    std::map<ToothID, std::map<int, MR::AffineXf3f>>
        toothTransforms; // ToothID -> stageIndex -> xf (not fdi: avoids supernumerary collisions)

    for ( const auto& toothKey : json.getMemberNames() )
    {
        const auto& stagesJson = json[toothKey];
        if ( !stagesJson.isObject() )
            continue;

        int keyNum = 0;
        try
        {
            keyNum = std::stoi( toothKey );
        }
        catch ( ... )
        {
            Logs::warn( "applyStagingFromJson: skipping invalid tooth key '{}'", toothKey );
            continue;
        }

        ToothID tid;
        // MeshLib-style exports use universal 1-32 as keys; try that first (avoids FDI 11..18 colliding with
        // universal).
        if ( keyNum >= 1 && keyNum <= 32 )
        {
            tid = ToothID::fromUniversal( keyNum );
            if ( !tid.isValid() )
            {
                Logs::warn( "applyStagingFromJson: invalid universal tooth number {}, skipping", keyNum );
                continue;
            }
        }
        else if ( ToothID::isValidFDI( keyNum ) )
            tid = ToothID::fromFdi( keyNum );
        else
        {
            Logs::warn( "applyStagingFromJson: tooth key {} is not universal 1-32 or valid FDI, skipping", keyNum );
            continue;
        }

        if ( !DataModel::getTooth( jawPair, tid ) )
        {
            Logs::warn( "applyStagingFromJson: tooth key {} (FDI {}) not in jawPair, skipping", keyNum, tid.fdi() );
            continue;
        }

        if ( tid.jawType() != jawType && jawType != JawType::Unknown )
            continue;

        const int fdi = tid.fdi();
        std::map<int, MR::AffineXf3f> stagesMap;

        for ( const auto& stageKey : stagesJson.getMemberNames() )
        {
            const auto& xfJson = stagesJson[stageKey];
            const std::optional<int> stageIdxOpt = parseStagingStageKeyToIndex( stageKey );
            if ( !stageIdxOpt )
                continue;

            const int stageIdx = *stageIdxOpt;

            auto xf = parseTransformFromJson( xfJson );
            if ( !xf )
            {
                Logs::warn(
                    "applyStagingFromJson: failed to parse transform for tooth {} (MeshLib key -> pipeline index {})",
                    fdi, stageIdx );
                continue;
            }

            stagesMap[stageIdx] = *xf;
        }

        if ( !stagesMap.empty() )
            toothTransforms[tid] = std::move( stagesMap );
    }

    // Keep only teeth with Stage_01-derived index in the temp map (others: no JSON staging for that tooth)
    for ( auto it = toothTransforms.begin(); it != toothTransforms.end(); )
    {
        if ( it->second.find( 0 ) == it->second.end() )
            it = toothTransforms.erase( it );
        else
            ++it;
    }

    if ( auto sw =
             DataModel::StageController::instance().switchTo( DataModel::StageController::instance().getInitial() );
         !sw )
    {
        return sw;
    }

    // No Stage_01 (or nothing left after filter): valid "empty" staging — final = initial for every tooth, no movement.
    if ( toothTransforms.empty() )
    {
        resetTeethStages( jawPair, DataModel::getTeethIds( jawPair, jawType ), false );
        DataModel::signal()( Event::Type::TeethStagingChanged );
        DataModel::initStageController( jawPair );
        return {};
    }

    if ( jawType == JawType::Unknown )
    {
        std::map<ToothID, std::map<int, MR::AffineXf3f>> upperTransforms;
        std::map<ToothID, std::map<int, MR::AffineXf3f>> lowerTransforms;
        for ( auto& [tid, sm] : toothTransforms )
        {
            const auto jt = tid.jawType();
            if ( jt == JawType::Upper )
                upperTransforms.emplace( tid, std::move( sm ) );
            else if ( jt == JawType::Lower )
                lowerTransforms.emplace( tid, std::move( sm ) );
            else
                Logs::warn( "applyStagingFromJson: tooth {} not in Upper/Lower jaw, skipping staging", tid.fdi() );
        }

        if ( auto r = applyStagingFromJsonForJaw(
                 jawPair, std::move( upperTransforms ), JawType::Upper, fillStagesStrategy );
             !r )
            return r;
        if ( auto r = applyStagingFromJsonForJaw(
                 jawPair, std::move( lowerTransforms ), JawType::Lower, fillStagesStrategy );
             !r )
            return r;
    }
    else
    {
        if ( auto r = applyStagingFromJsonForJaw( jawPair, std::move( toothTransforms ), jawType, fillStagesStrategy );
             !r )
            return r;
    }

    DataModel::signal()( Event::Type::TeethStagingChanged );
    DataModel::initStageController( jawPair );
    return {};
}

namespace
{
/// Always emits explicit `A`+`b`. MeshLib `serializeToJson(AffineXf)` may omit identity `A`/`b`, which breaks ML
/// import pipelines (LibraryEditor / consoles) that require both.
void fillMeshLibXfJsonNodeAlways( const MR::AffineXf3f& xf, Json::Value& xfOut )
{
    MR::serializeToJson( xf.A, xfOut["A"], false );
    MR::serializeToJson( xf.b, xfOut["b"] );
}
} // namespace

Json::Value meshLibTransformJsonFromAffineXf( const MR::AffineXf3f& xf )
{
    Json::Value root( Json::objectValue );
    root["Name"] = "MeshLib Transform";
    root["UniformScale"] = true;
    fillMeshLibXfJsonNodeAlways( xf, root["XF"] );
    return root;
}

Json::Value makeIdentityMeshLibTransformJson()
{
    return meshLibTransformJsonFromAffineXf( MR::AffineXf3f{} );
}

namespace
{
const char* stagingKeyPointTypeName( const DataModel::StagingKeyPointType t )
{
    switch ( t )
    {
    case DataModel::StagingKeyPointType::Initial:
        return "Initial";
    case DataModel::StagingKeyPointType::Manual:
        return "Manual";
    case DataModel::StagingKeyPointType::Calculated:
        return "Calculated";
    case DataModel::StagingKeyPointType::Final:
        return "Final";
    case DataModel::StagingKeyPointType::Overcorrection:
        return "Overcorrection";
    }
    return "Unknown";
}

// Zero-pad to at least two digits (matches the ML export tooth-key / Stage_NN convention; round-trippable by stoi).
std::string pad2( const int n )
{
    const std::string s = std::to_string( n );
    return s.size() < 2 ? std::string( 2 - s.size(), '0' ) + s : s;
}
} // namespace

Json::Value stagingToMeshLibJson(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int presenceStageIndex, const bool keyPointsOnly,
    const MR::AffineXf3f* toMlBasisXf )
{
    Json::Value root( Json::objectValue );
    if ( !jawPair )
        return root;

    // Optional basis normalisation: conjugate each stage transform into the ML-model basis. nullptr -> raw.
    const MR::AffineXf3f preXf = toMlBasisXf ? *toMlBasisXf : MR::AffineXf3f{};
    const MR::AffineXf3f preXfInv = preXf.inverse();
    const auto toBasis = [&]( const MR::AffineXf3f& xf ) -> MR::AffineXf3f
    {
        return toMlBasisXf ? ( preXf * xf * preXfInv ) : xf;
    };

    for ( const std::shared_ptr<DataModel::Tooth>& tooth :
          DataModel::getTeethPresented( jawPair, presenceStageIndex, JawType::Unknown ) )
    {
        if ( !tooth )
            continue;
        const DataModel::ToothStages& stages = tooth->getStages();

        Json::Value perTooth( Json::objectValue );
        perTooth["Strategy"] = stages.getStrategy();

        Json::Value stagesJson( Json::objectValue );
        if ( keyPointsOnly )
        {
            // Only the stored (sparse) key points: the full trajectory for imported console data, the canonical
            // key-point set for hand-edited cases.
            for ( auto it = stages.begin(); it != stages.end(); ++it )
            {
                Json::Value sv = meshLibTransformJsonFromAffineXf( toBasis( it->second.xf ) );
                sv["Type"] = stagingKeyPointTypeName( it->second.type );
                stagesJson["Stage_" + pad2( it->first + 1 )] = std::move( sv );
            }
        }
        else
        {
            // Every stage 0..count-1; a stage with no key point forward-fills the previous transform and is
            // marked "Calculated" (no true interpolation).
            const int cnt = stages.count();
            MR::AffineXf3f carryXf;
            DataModel::StagingKeyPointType carryType = DataModel::StagingKeyPointType::Initial;
            bool filled = false;
            for ( int idx = 0; idx < cnt; ++idx )
            {
                if ( stages.hasKeyPoint( idx ) )
                {
                    const DataModel::StagingKeyPoint kp = stages.getKeyPoint( idx );
                    carryXf = kp.xf;
                    carryType = kp.type;
                    filled = false;
                }
                else
                    filled = true;
                Json::Value sv = meshLibTransformJsonFromAffineXf( toBasis( carryXf ) );
                sv["Type"] = filled ? "Calculated" : stagingKeyPointTypeName( carryType );
                stagesJson["Stage_" + pad2( idx + 1 )] = std::move( sv );
            }
        }
        perTooth["Stages"] = std::move( stagesJson );

        root[pad2( tooth->getToothID().universal() )] = std::move( perTooth );
    }
    return root;
}

namespace
{

MR::AffineXf3f interpolateToothStageTransform(
    const std::shared_ptr<DataModel::Tooth>& tooth, const int stageIndex, const DataModel::ToothStages& stages )
{
    const auto closestKeyPoints = stages.getClosestKeyPoints( stageIndex );

    if ( closestKeyPoints.first )
    {
        const auto& it1 = *closestKeyPoints.first;
        if ( closestKeyPoints.second )
        {
            const auto& it2 = *closestKeyPoints.second;
            const float d1 = static_cast<float>( stageIndex - it1->first );
            const float d2 = static_cast<float>( it2->first - stageIndex );
            const float w = d1 / ( d1 + d2 );
            return XfUtils::slerp( it1->second.xf, it2->second.xf, w, tooth->getOrigin() );
        }
        return it1->second.xf;
    }
    return stageIndex < 1 ? stages.getInitialXf() : stages.getFinalXf();
}

} // namespace

MR::AffineXf3f calcToothStageTransform(
    const std::shared_ptr<Tooth>& tooth, const int stageIndex,
    DataModel::ToothMotionType motionType /* = DataModel::ToothMotionType::Combined */ )
{
    const auto stages = getToothStagesForMotionType( tooth, motionType );
    return interpolateToothStageTransform( tooth, stageIndex, stages );
}

MR::AffineXf3f calcToothStageTransform(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex )
{
    if ( const auto tooth = getTooth( jawPair, tid ) )
    {
        return calcToothStageTransform( tooth, stageIndex );
    }
    return {};
}

DentalContainer<MR::AffineXf3f> calcTeethStageTransform(
    const std::shared_ptr<JawPair>& jawPair, const int stageIndex, const JawType jawType, ExactToothType toothType )
{
    DentalContainer<MR::AffineXf3f> transforms;
    for ( const auto& tooth : getTeeth( jawPair, jawType, toothType ) )
    {
        transforms[tooth.id()] = calcToothStageTransform( *tooth, stageIndex );
    }
    return transforms;
}

MR::AffineXf3f calcToothStageGlobalTransform(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex, const bool withVirtualBiteJump )
{
    return getJawGlobalTransform( jawPair, tid.jawType(), stageIndex, withVirtualBiteJump ) *
        calcToothStageTransform( jawPair, tid, stageIndex );
}

MR::AffineXf3f calcToothStageWorldTransform(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex, const bool withVirtualBiteJump )
{
    return getJawWorldTransform( jawPair, tid.jawType(), stageIndex, withVirtualBiteJump ) *
        calcToothStageTransform( jawPair, tid, stageIndex );
}

MR::AffineXf3f calcToothActiveTransform( const ToothID tid )
{
    return calcToothStageTransform( getActiveJawPair(), tid, StageController::instance().getActive().index );
}

DentalContainer<MR::AffineXf3f> calcTeethStageOrCurrentTransforms(
    const std::shared_ptr<JawPair>& jawPair, const DentalBitset& index, const std::optional<int> stageIndex )
{
    DentalContainer<MR::AffineXf3f> transforms;
    for ( const ToothID tid : index )
    {
        if ( stageIndex )
            transforms[tid] = calcToothStageTransform( jawPair, tid, *stageIndex );
        else
            transforms[tid] = getTooth( jawPair, tid )->xf();
    }
    return transforms;
}

void applyToothStageTransform( const std::shared_ptr<Tooth>& tooth, const int stageIndex )
{
    tooth->setXf( calcToothStageTransform( tooth, stageIndex ) );
}

bool applyToothStageTransform( const std::shared_ptr<JawPair>& jawPair, const ToothID fdi, const int stageIndex )
{
    const auto tooth = getTooth( jawPair, fdi );
    if ( !tooth )
    {
        return false;
    }
    applyToothStageTransform( tooth, stageIndex );
    return true;
}

void setToothStageTransform(
    const std::shared_ptr<Tooth>& tooth, const int stageIndex, const MR::AffineXf3f& transform )
{
    tooth->getStages().setKeyPointXf( stageIndex, transform );
}

void setToothStageTransform(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex, const MR::AffineXf3f& transform )
{
    if ( const auto tooth = getTooth( jawPair, tid ) )
    {
        setToothStageTransform( tooth, stageIndex, transform );
    }
}

void addToothStage(
    const std::shared_ptr<Tooth>& tooth, const int stageIndex, const MR::AffineXf3f& transform,
    StagingKeyPointType type, MovementFilter filter, ToothMotionType motionType, StagingKeyPointOrigin origin )
{
    if ( stageIndex > tooth->getStages().getFinalStageIndex() )
    {
        const std::string error = fmt::format(
            "DataModel::addToothStage: stageIndex {} after tooth final stage index {}", stageIndex,
            tooth->getStages().getFinalStageIndex() );
        MLHelpers::fatalError( error );
    }
    else
        tooth->getStages().setKeyPoint(
            stageIndex, StagingKeyPoint( transform, type, filter, motionType, PonticKeyPointType::Auto, origin ) );
}

bool isToothStageExists( const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex )
{
    if ( const auto tooth = getTooth( jawPair, tid ) )
    {
        return tooth->getStages().hasKeyPoint( stageIndex );
    }
    return false;
}

ToothStages getToothStagesForMotionType( std::shared_ptr<Tooth> tooth, ToothMotionType motionType )
{
    switch ( motionType )
    {
    case ToothMotionType::Translation:
        {
            const auto [translationStages, _] = splitStages( tooth );
            return translationStages;
        }
    case ToothMotionType::Rotation:
        {
            const auto [_, rotationStages] = splitStages( tooth );
            return rotationStages;
        }
    case ToothMotionType::All:
    default:
        return tooth->getStages();
    }
}

std::pair<ToothStages, ToothStages> splitStages( const std::shared_ptr<DataModel::Tooth>& tooth )
{
    if ( tooth->getStages().getFinalXf() == tooth->getStages().getInitialXf() )
    {
        return std::make_pair( tooth->getStages(), tooth->getStages() );
    }

    static const auto extractTranslation = []( const MR::AffineXf3f& xf, const MR::Vector3f& toothOrigin )
    {
        return MR::AffineXf3f::translation( xf( toothOrigin ) - toothOrigin );
    };

    static const auto extractRotation = []( const MR::AffineXf3f& xf, const MR::Vector3f& toothOrigin )
    {
        MR::AffineXf3f rotationXf =
            MR::AffineXf3f::translation( toothOrigin ) * MR::AffineXf3f::translation( -xf( toothOrigin ) ) * xf;
        rotationXf = MR::AffineXf3f::linear( rotationXf.A );
        return rotationXf;
    };

    const MR::Vector3f& toothCenter = tooth->getOrigin();
    const auto& stages = tooth->getStages();

    std::map<int, StagingKeyPoint> translationKeyPoints;
    std::map<int, StagingKeyPoint> rotationKeyPoints;
    int finalTranslationIndex = 1;
    int finalRotationIndex = 1;
    for ( const auto& [index, keyPoint] : stages )
    {
        bool doAddTranslationStage = true;
        bool doAddRotationStage = true;
        if ( index > stages.getInitialStageIndex() && index != stages.getFinalStageIndex() &&
             index != stages.count() - 1 )
        {
            const ToothMotionType motionType = keyPoint.motionType;
            doAddTranslationStage =
                ( motionType == ToothMotionType::Translation ) || ( motionType == ToothMotionType::All );

            doAddRotationStage = ( motionType == ToothMotionType::Rotation ) || ( motionType == ToothMotionType::All );
        }

        if ( doAddTranslationStage )
        {
            auto keyPointTr = keyPoint;
            keyPointTr.xf = extractTranslation( keyPoint.xf, toothCenter );
            translationKeyPoints[index] = keyPointTr;
        }

        if ( doAddRotationStage )
        {
            auto keyPointRot = keyPoint;
            keyPointRot.xf = extractRotation( keyPoint.xf, toothCenter );
            rotationKeyPoints[index] = keyPointRot;
        }
        if ( index == stages.getFinalStageIndex() )
        {
            translationKeyPoints[index].type = DataModel::StagingKeyPointType::Final;
            rotationKeyPoints[index].type = DataModel::StagingKeyPointType::Final;
            finalTranslationIndex = index;
            finalRotationIndex = index;
        }
    }

    ToothStages translationStages = tooth->getStages();
    translationStages.initStages();
    translationStages.moveKeyPoint( translationStages.getFinalStageIndex(), finalTranslationIndex, false );
    for ( const auto& [index, keyPoint] : translationKeyPoints )
        translationStages.setKeyPoint( index, keyPoint );

    ToothStages rotationStages = tooth->getStages();
    rotationStages.initStages();
    rotationStages.moveKeyPoint( rotationStages.getFinalStageIndex(), finalRotationIndex, false );
    for ( const auto& [index, keyPoint] : rotationKeyPoints )
        rotationStages.setKeyPoint( index, keyPoint );

    return std::make_pair( translationStages, rotationStages );
}

ToothStages mergeToothStages(
    const std::shared_ptr<Tooth>& tooth, const ToothStages& translationStages, const ToothStages& rotationStages )
{
    ToothStages mergedStages;
    // copy data from stages (strategy_)
    mergedStages = translationStages;
    // reset stages
    mergedStages.initStages();

    int finalStageIndex = 1;

    std::set<int> stageIndices;
    for ( const auto& [index, keyPoint] : translationStages )
    {
        if ( keyPoint.type == DataModel::StagingKeyPointType::Final && finalStageIndex < index )
            finalStageIndex = index;

        stageIndices.insert( index );
    }
    for ( const auto& [index, keyPoint] : rotationStages )
    {
        if ( keyPoint.type == DataModel::StagingKeyPointType::Final && finalStageIndex < index )
            finalStageIndex = index;

        stageIndices.insert( index );
    }

    const int initialStageIndex = *stageIndices.begin();
    mergedStages.moveKeyPoint( mergedStages.getFinalStageIndex(), finalStageIndex, false );
    mergedStages.moveKeyPoint( mergedStages.getInitialStageIndex(), initialStageIndex, false );

    for ( int index : stageIndices )
    {
        DataModel::StagingKeyPointType type = DataModel::StagingKeyPointType::Manual;
        DataModel::StagingKeyPointOrigin origin = DataModel::StagingKeyPointOrigin::Unknown;
        bool isTranslation = false;
        bool isRotation = false;
        if ( auto it = translationStages.find( index ); it != translationStages.end() )
        {
            type = it->second.type;
            origin = it->second.origin;
            isTranslation = true;
        }
        if ( auto it = rotationStages.find( index ); it != rotationStages.end() )
        {
            type = it->second.type;
            origin = it->second.origin;
            isRotation = true;
        }

        if ( index == initialStageIndex )
        {
            type = DataModel::StagingKeyPointType::Initial;
            isTranslation = true;
            isRotation = true;
        }
        if ( index == finalStageIndex )
        {
            type = DataModel::StagingKeyPointType::Final;
            isTranslation = true;
            isRotation = true;
        }

        if ( type == DataModel::StagingKeyPointType::Initial && index != initialStageIndex )
        {
            type = DataModel::StagingKeyPointType::Manual;
        }
        if ( type == DataModel::StagingKeyPointType::Final && index != finalStageIndex )
        {
            type = DataModel::StagingKeyPointType::Manual;
        }

        DataModel::MovementFilter filter;

        if ( index != initialStageIndex && index != finalStageIndex )
        {
            auto closestStages = translationStages.getClosestKeyPoints( index );
            if ( closestStages.first && closestStages.second )
            {
                const DataModel::MovementFilter& translationFilter = ( *closestStages.second )->second.movementFilter;

                filter.showAllTranslation = translationFilter.showAllTranslation;
                filter.showOcclusal = translationFilter.showOcclusal;
                filter.showMesial = translationFilter.showMesial;
                filter.showBuccal = translationFilter.showBuccal;
            }

            closestStages = rotationStages.getClosestKeyPoints( index );
            if ( closestStages.first && closestStages.second )
            {
                const DataModel::MovementFilter& rotationFilter = ( *closestStages.second )->second.movementFilter;

                filter.showAllRotation = rotationFilter.showAllRotation;
                filter.showRotation = rotationFilter.showRotation;
                filter.showInclination = rotationFilter.showInclination;
                filter.showAngulation = rotationFilter.showAngulation;
            }
        }

        // translate back from tooth origin to world origin
        MR::AffineXf3f mergedXf = MR::AffineXf3f::translation( -tooth->getOrigin() );

        // apply rotate( interpolated ):
        MR::AffineXf3f rotationXf = interpolateToothStageTransform( tooth, index, rotationStages );
        rotationXf = MR::AffineXf3f::linear( rotationXf.A );
        mergedXf = rotationXf * mergedXf;

        // translate back to tooth origin
        mergedXf = MR::AffineXf3f::translation( tooth->getOrigin() ) * mergedXf;

        // apply translate( interpolated ):
        MR::AffineXf3f translationXf = interpolateToothStageTransform( tooth, index, translationStages );
        translationXf = MR::AffineXf3f::translation( translationXf.b );
        mergedXf = translationXf * mergedXf;

        // OrthoNormalize xf just in case to avoid introducing scaling due to xf manipulations
        if ( !XfUtils::isOrthonormal( mergedXf.A ) )
        {
            mergedXf = XfUtils::xfOrthoNormalize( mergedXf );
        }

        ToothMotionType motionType = ToothMotionType::All;
        if ( isTranslation != isRotation )
        {
            motionType = isTranslation ? ToothMotionType::Translation : ToothMotionType::Rotation;
        }
        mergedStages.setKeyPoint(
            index, { mergedXf, type, filter, motionType, DataModel::PonticKeyPointType::Auto, origin } );
    }

    return mergedStages;
}

int getActiveStageIndex()
{
    return DataModel::StageController::instance().getActive().index;
}

int getTeethFinalStageIndex( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    int finalStage = 0;
    for ( const std::shared_ptr<Tooth>& tooth : getTeeth( jawPair, jawType ) )
        finalStage = std::max( finalStage, tooth->getStages().getFinalStageIndex() );
    return finalStage;
}

int getTeethStagesCount( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    int count = 0;
    for ( const std::shared_ptr<Tooth>& tooth : getTeeth( jawPair, jawType ) )
    {
        const auto countToothStages = tooth->getStages().count();
        if ( count < countToothStages )
            count = countToothStages;
    }
    // teeth always carry the initial and the final key points, so an untreated jaw would report a stage nobody wears
    if ( !hasTeethMovement( jawPair, jawType ) )
        count = std::min( count, 1 );
    return count;
}

int getAlignersCount( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    return std::max( 0, getTeethStagesCount( jawPair, jawType ) - 1 );
}

} // namespace DataModel
