#include "StagingStrategies.h"

#include "CaseObjects.h"
#include "DataModelUtils.h"
#include "DentalBitset.h"
#include "DentalContainer.h"
#include "JawQuadrant.h"
#include "StageController.h"
#include "TeethIPRUtils.h"
#include "TeethTransforms.h"
#include "Tooth.h"
#include "ToothStagesUtils.h"
#include "TreatmentPlanStrategy.h"

#include "Geometry/XfUtils.h"

#include "Utils/Logs.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRQuaternion.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <iterator>
#include <map>
#include <memory>
#include <vector>

namespace
{

DataModel::StagingKeyPoint strategyKeyPoint( const MR::AffineXf3f& xf )
{
    return DataModel::StagingKeyPoint::withOrigin( xf, DataModel::StagingKeyPointOrigin::Strategy );
}

void sFillKeyPointsToTheFinalPosition(
    const std::shared_ptr<DataModel::JawPair>& jawPair,
    DentalContainer<std::map<int, DataModel::StagingKeyPoint>>& keyPointsByTooth,
    StagingStrategies::StagingSpeed speed )
{
    int finalStageIndex = 0;
    for ( const auto& it : keyPointsByTooth )
    {
        const std::map<int, DataModel::StagingKeyPoint>& keyPoints = it.value();

        if ( !keyPoints.empty() )
        {
            finalStageIndex = std::max( finalStageIndex, keyPoints.rbegin()->first );
        }
    }

    const DentalContainer<DataModel::ClinicalRestriction>& stageRestrictions = jawPair->getStageRestrictions();

    if ( speed == StagingStrategies::StagingSpeed::Maximum )
    {
        for ( auto it : keyPointsByTooth )
        {
            std::map<int, DataModel::StagingKeyPoint>& keyPoints = it.value();
            const ToothID& toothId = it.id();
            auto tooth = DataModel::getTooth( jawPair, toothId );

            if ( tooth && stageRestrictions.index()[toothId] && !keyPoints.empty() )
            {
                MR::AffineXf3f currentXf = keyPoints.rbegin()->second.xf;
                keyPoints.emplace( finalStageIndex, strategyKeyPoint( currentXf ) );

                int requiredStagesCount =
                    static_cast<int>( std::ceil( ( DataModel::findStageNumberRequirementBetweenToothTransforms(
                        tooth, currentXf, tooth->getStages().getFinalXf(), stageRestrictions[toothId] ) ) ) );

                keyPoints.emplace(
                    finalStageIndex + requiredStagesCount, strategyKeyPoint( tooth->getStages().getFinalXf() ) );
            }
        }
    }
    else if ( speed == StagingStrategies::StagingSpeed::Average )
    {
        int maxRequiredStagesCount = 0;
        for ( auto it : keyPointsByTooth )
        {
            std::map<int, DataModel::StagingKeyPoint>& keyPoints = it.value();
            const ToothID& toothId = it.id();
            auto tooth = DataModel::getTooth( jawPair, toothId );

            if ( tooth && stageRestrictions.index()[toothId] && !keyPoints.empty() )
            {
                MR::AffineXf3f currentXf = keyPoints.rbegin()->second.xf;
                keyPoints.emplace( finalStageIndex, strategyKeyPoint( currentXf ) );

                int requiredStagesCount =
                    static_cast<int>( std::ceil( ( DataModel::findStageNumberRequirementBetweenToothTransforms(
                        tooth, currentXf, tooth->getStages().getFinalXf(), stageRestrictions[toothId] ) ) ) );

                maxRequiredStagesCount = std::max( maxRequiredStagesCount, requiredStagesCount );
            }
        }

        for ( auto it : keyPointsByTooth )
        {
            std::map<int, DataModel::StagingKeyPoint>& keyPoints = it.value();
            const ToothID& toothId = it.id();
            auto tooth = DataModel::getTooth( jawPair, toothId );

            if ( tooth && stageRestrictions.index()[toothId] && !keyPoints.empty() )
            {
                keyPoints.emplace(
                    finalStageIndex + maxRequiredStagesCount, strategyKeyPoint( tooth->getStages().getFinalXf() ) );
            }
        }
    }
}

DentalContainer<std::map<int, DataModel::StagingKeyPoint>> sFillKeyPointsBeforeStartStageFromDataModel(
    const std::shared_ptr<DataModel::JawPair>& jawPair,
    const DentalContainer<std::map<int, DataModel::StagingKeyPoint>>& keyPointsByTooth, int startStage )
{
    DentalContainer<std::map<int, DataModel::StagingKeyPoint>> filledKeyPointsByTooth = keyPointsByTooth;
    for ( const auto& it : keyPointsByTooth )
    {
        const ToothID& toothId = it.id();
        auto tooth = DataModel::getTooth( jawPair, toothId );

        if ( tooth )
        {
            std::map<int, DataModel::StagingKeyPoint> keyPoints = filledKeyPointsByTooth[toothId];

            const DataModel::ToothStages& stages = tooth->getStages();
            for ( const auto& stage : stages )
            {
                int stageNumber = stage.first;
                DataModel::StagingKeyPoint keyPointData = stage.second;

                if ( keyPointData.type == DataModel::StagingKeyPointType::Final )
                {
                    keyPointData.type = DataModel::StagingKeyPointType::Manual;
                }

                if ( stageNumber > startStage )
                {
                    if ( keyPointData.xf != stages.getInitialXf() )
                    {
                        keyPointData.xf = DataModel::calcToothStageTransform( jawPair, toothId, startStage );
                        keyPoints[startStage] = keyPointData;
                    }

                    break;
                }

                keyPoints[stageNumber] = keyPointData;
            }

            filledKeyPointsByTooth[toothId] = keyPoints;
        }
    }

    return filledKeyPointsByTooth;
}

void sInsertKeyPointsToDataModel(
    const std::shared_ptr<DataModel::JawPair>& jawPair,
    const DentalContainer<std::map<int, DataModel::StagingKeyPoint>>& keyPointsByTooth )
{
    for ( const auto& it : keyPointsByTooth )
    {
        const ToothID& toothId = it.id();
        std::map<int, DataModel::StagingKeyPoint> keyPoints = it.value();

        if ( const auto tooth = DataModel::getTooth( jawPair, toothId ) )
        {
            auto& stages = tooth->getStages();

            stages.initStages();

            if ( keyPoints.empty() )
                continue;

            while ( keyPoints.size() > 1 )
            {
                auto itLast = keyPoints.rbegin();
                auto itPrev = std::next( itLast );
                if ( XfUtils::closeEnough(
                         itLast->second.xf, stages.getFinalXf(), DataModel::ToothStages::COMBINED_XF_EPSILON ) &&
                     XfUtils::closeEnough(
                         itPrev->second.xf, stages.getFinalXf(), DataModel::ToothStages::COMBINED_XF_EPSILON ) )
                {
                    // delete last element and continue
                    itPrev->second.xf = stages.getFinalXf();
                    keyPoints.erase( itLast->first );
                    continue;
                }
                break;
            }

            const auto finalStageIndex = keyPoints.rbegin()->first;
            for ( int i = 0; i < finalStageIndex - 1; ++i )
                stages.insert( 1 );

            for ( const auto& [stageIndex, keyPointData] : keyPoints )
            {
                if ( stageIndex != finalStageIndex && stageIndex != 0 )
                {
                    stages.setKeyPoint( stageIndex, keyPointData );
                }
            }
        }
    }
}

void sApplyDistalizationStrategyByQuadrants(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ::StagingStrategies::DistalizationStrategyParams& params,
    JawType jawType )
{
    const DentalContainer<DataModel::ClinicalRestriction>& stageRestrictions = jawPair->getStageRestrictions();

    DentalContainer<std::map<int, DataModel::StagingKeyPoint>> keyPointsByTooth;
    std::map<JawQuadrant, std::vector<ToothID>> existingTeethByQuadrants;

    const auto& quadrants = ( jawType == JawType::Upper ) ? DataModel::upperQuadrants : DataModel::lowerQuadrants;
    for ( auto quadrant : quadrants )
    {
        std::vector<ToothID> existingQuadrantTeeth;

        const auto quadrantTeeth = DataModel::getQuadrantTeeth( jawPair, quadrant );
        for ( const auto& tooth : quadrantTeeth )
        {
            const auto toothId = tooth.id();
            if ( DataModel::isToothMovable( jawPair, toothId ) )
            {
                if ( stageRestrictions.index()[toothId] )
                {
                    existingQuadrantTeeth.push_back( toothId );

                    std::map<int, DataModel::StagingKeyPoint> keyPoints;
                    keyPointsByTooth[toothId] = keyPoints;
                }
            }
            else
                DataModel::resetToothStages( jawPair, toothId, false );
        }

        if ( quadrant == JawQuadrant::UpperLeft || quadrant == JawQuadrant::LowerRight )
            std::reverse( existingQuadrantTeeth.begin(), existingQuadrantTeeth.end() );

        existingTeethByQuadrants[quadrant] = existingQuadrantTeeth;
    }

    keyPointsByTooth = sFillKeyPointsBeforeStartStageFromDataModel( jawPair, keyPointsByTooth, params.startStage );

    // apply strategy to stages in keyPointsByTooth starting from startStage
    for ( const auto& [quadrant, existingQuadrantTeeth] : existingTeethByQuadrants )
    {
        int stageWhenPosteriorStarts = params.startStage;
        int stageWhenAnteriorsStart = params.startStage;
        for ( const auto& toothId : existingQuadrantTeeth )
        {
            auto tooth = DataModel::getTooth( jawPair, toothId );
            const DataModel::ToothStages stages = tooth->getStages();
            if ( tooth && stageRestrictions.index()[toothId] )
            {
                std::map<int, DataModel::StagingKeyPoint>& keyPoints = keyPointsByTooth[toothId];

                MR::AffineXf3f startXf;
                if ( keyPoints.contains( params.startStage ) )
                {
                    startXf = keyPoints[params.startStage].xf;
                }
                else
                {
                    startXf = stages.getInitialXf();
                }

                int requiredStagesCount =
                    static_cast<int>( std::ceil( ( DataModel::findStageNumberRequirementBetweenToothTransforms(
                        tooth, startXf, stages.getFinalXf(), stageRestrictions[toothId], params.motionType ) ) ) );
                MR::AffineXf3f endXf = TeethTransforms::filterMotionFromTransform(
                    stages.getFinalXf(), startXf, tooth, params.motionType );

                if ( toothId.isPosterior() )
                {
                    keyPoints.emplace( stageWhenPosteriorStarts, strategyKeyPoint( startXf ) );
                    keyPoints.emplace( stageWhenPosteriorStarts + requiredStagesCount, strategyKeyPoint( endXf ) );

                    stageWhenAnteriorsStart = stageWhenPosteriorStarts + requiredStagesCount;
                    stageWhenPosteriorStarts +=
                        static_cast<int>( std::ceil( static_cast<float>( requiredStagesCount ) / params.fraction ) );
                }
                else
                {
                    keyPoints.emplace( stageWhenAnteriorsStart, strategyKeyPoint( startXf ) );
                    keyPoints.emplace( stageWhenAnteriorsStart + requiredStagesCount, strategyKeyPoint( endXf ) );
                }
            }
        }
    }

    if ( params.motionType == DataModel::ToothMotionType::Translation ||
         params.motionType == DataModel::ToothMotionType::Rotation )
    {
        sFillKeyPointsToTheFinalPosition( jawPair, keyPointsByTooth, params.speed );
    }

    sInsertKeyPointsToDataModel( jawPair, keyPointsByTooth );
}

void sApplyDistalizationStrategyByJaws(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ::StagingStrategies::DistalizationStrategyParams& params,
    JawType jawType )
{
    const DentalContainer<DataModel::ClinicalRestriction>& stageRestrictions = jawPair->getStageRestrictions();

    DentalContainer<std::map<int, DataModel::StagingKeyPoint>> keyPointsByTooth;

    for ( const auto toothId : DataModel::getTeethIds( jawPair, jawType ) )
    {
        if ( DataModel::isToothMovable( jawPair, toothId ) )
        {
            if ( stageRestrictions.index()[toothId] )
            {
                std::map<int, DataModel::StagingKeyPoint> keyPoints;
                keyPointsByTooth[toothId] = keyPoints;
            }
        }
        else
            DataModel::resetToothStages( jawPair, toothId, false );
    }

    keyPointsByTooth = sFillKeyPointsBeforeStartStageFromDataModel( jawPair, keyPointsByTooth, params.startStage );

    // apply strategy to stages in keyPointsByTooth starting from startStage
    const auto quadrant = ( jawType == JawType::Upper ) ? JawQuadrant::UpperRight : JawQuadrant::LowerLeft;

    int stageWhenPosteriorStarts = params.startStage;
    int stageWhenAnteriorsStart = params.startStage;

    auto moveableJawTeeth = DataModel::getTeethIdsMovable( jawPair, jawType );
    decltype( moveableJawTeeth ) moveableJawTeethFiltered;

    for ( const auto toothId : moveableJawTeeth )
    {
        if ( toothId.isAnterior() )
        {
            moveableJawTeethFiltered.set( toothId, true );
        }
        else
        {
            const auto symmetricToothId = toothId.symmetric();
            if ( moveableJawTeeth[symmetricToothId] )
            {
                moveableJawTeethFiltered.set( toothId, toothId.quadrant() == quadrant );
            }
            else
            {
                moveableJawTeethFiltered.set( toothId, true );
            }
        }
    }

    for ( const auto toothId : moveableJawTeethFiltered )
    {
        const auto symmetricToothId = toothId.symmetric();

        std::shared_ptr<DataModel::Tooth> tooth;
        if ( DataModel::isToothMovable( jawPair, toothId ) && stageRestrictions.index()[toothId] )
        {
            tooth = DataModel::getTooth( jawPair, toothId );
        }

        std::shared_ptr<DataModel::Tooth> symmetricTooth;
        if ( DataModel::isToothMovable( jawPair, symmetricToothId ) && stageRestrictions.index()[symmetricToothId] )
        {
            symmetricTooth = DataModel::getTooth( jawPair, symmetricToothId );
        }

        if ( toothId.isPosterior() )
        {
            int requiredStagesCount = 0;
            if ( tooth && symmetricTooth )
            {
                const DataModel::ToothStages stages = tooth->getStages();

                std::map<int, DataModel::StagingKeyPoint>& keyPoints = keyPointsByTooth[toothId];
                MR::AffineXf3f startXf;
                if ( keyPoints.contains( params.startStage ) )
                {
                    startXf = keyPoints[params.startStage].xf;
                }
                else
                {
                    startXf = stages.getInitialXf();
                }

                const DataModel::ToothStages symmetricToothStages = symmetricTooth->getStages();

                std::map<int, DataModel::StagingKeyPoint>& symmetricToothKeyPoints = keyPointsByTooth[symmetricToothId];
                MR::AffineXf3f symmetricToothStartXf;
                if ( symmetricToothKeyPoints.contains( params.startStage ) )
                {
                    symmetricToothStartXf = symmetricToothKeyPoints[params.startStage].xf;
                }
                else
                {
                    symmetricToothStartXf = symmetricToothStages.getInitialXf();
                }

                requiredStagesCount =
                    static_cast<int>( std::ceil( ( DataModel::findStageNumberRequirementBetweenToothTransforms(
                        tooth, startXf, stages.getFinalXf(), stageRestrictions[toothId], params.motionType ) ) ) );
                MR::AffineXf3f endXf = TeethTransforms::filterMotionFromTransform(
                    stages.getFinalXf(), startXf, tooth, params.motionType );

                int requiredStagesCountSymmetric =
                    static_cast<int>( std::ceil( ( DataModel::findStageNumberRequirementBetweenToothTransforms(
                        symmetricTooth, symmetricToothStartXf, symmetricToothStages.getFinalXf(),
                        stageRestrictions[symmetricToothId], params.motionType ) ) ) );
                MR::AffineXf3f endXfSymmetric = TeethTransforms::filterMotionFromTransform(
                    symmetricToothStages.getFinalXf(), symmetricToothStartXf, symmetricTooth, params.motionType );

                requiredStagesCount = std::max( requiredStagesCount, requiredStagesCountSymmetric );

                keyPoints.emplace( stageWhenPosteriorStarts, strategyKeyPoint( startXf ) );
                keyPoints.emplace( stageWhenPosteriorStarts + requiredStagesCount, strategyKeyPoint( endXf ) );

                symmetricToothKeyPoints.emplace( stageWhenPosteriorStarts, strategyKeyPoint( symmetricToothStartXf ) );
                symmetricToothKeyPoints.emplace(
                    stageWhenPosteriorStarts + requiredStagesCount, strategyKeyPoint( endXfSymmetric ) );
            }
            else if ( tooth )
            {
                const DataModel::ToothStages stages = tooth->getStages();

                std::map<int, DataModel::StagingKeyPoint>& keyPoints = keyPointsByTooth[toothId];
                MR::AffineXf3f startXf;
                if ( keyPoints.contains( params.startStage ) )
                {
                    startXf = keyPoints[params.startStage].xf;
                }
                else
                {
                    startXf = stages.getInitialXf();
                }

                requiredStagesCount =
                    static_cast<int>( std::ceil( ( DataModel::findStageNumberRequirementBetweenToothTransforms(
                        tooth, startXf, stages.getFinalXf(), stageRestrictions[toothId], params.motionType ) ) ) );

                MR::AffineXf3f endXf = TeethTransforms::filterMotionFromTransform(
                    stages.getFinalXf(), startXf, tooth, params.motionType );

                keyPoints.emplace( stageWhenPosteriorStarts, strategyKeyPoint( startXf ) );
                keyPoints.emplace( stageWhenPosteriorStarts + requiredStagesCount, strategyKeyPoint( endXf ) );
            }
            else if ( symmetricTooth )
            {
                const DataModel::ToothStages symmetricToothStages = symmetricTooth->getStages();

                std::map<int, DataModel::StagingKeyPoint>& symmetricToothKeyPoints = keyPointsByTooth[symmetricToothId];
                MR::AffineXf3f symmetricToothStartXf;
                if ( symmetricToothKeyPoints.contains( params.startStage ) )
                {
                    symmetricToothStartXf = symmetricToothKeyPoints[params.startStage].xf;
                }
                else
                {
                    symmetricToothStartXf = symmetricToothStages.getInitialXf();
                }

                requiredStagesCount =
                    static_cast<int>( std::ceil( ( DataModel::findStageNumberRequirementBetweenToothTransforms(
                        symmetricTooth, symmetricToothStartXf, symmetricToothStages.getFinalXf(),
                        stageRestrictions[symmetricToothId], params.motionType ) ) ) );

                MR::AffineXf3f endXfSymmetric = TeethTransforms::filterMotionFromTransform(
                    symmetricToothStages.getFinalXf(), symmetricToothStartXf, symmetricTooth, params.motionType );

                symmetricToothKeyPoints.emplace( stageWhenPosteriorStarts, strategyKeyPoint( symmetricToothStartXf ) );
                symmetricToothKeyPoints.emplace(
                    stageWhenPosteriorStarts + requiredStagesCount, strategyKeyPoint( endXfSymmetric ) );
            }

            if ( tooth || symmetricTooth )
            {
                stageWhenAnteriorsStart = stageWhenPosteriorStarts + requiredStagesCount;
                stageWhenPosteriorStarts +=
                    static_cast<int>( std::ceil( static_cast<float>( requiredStagesCount ) / params.fraction ) );
            }
        }
        else // anteriors
        {
            if ( tooth )
            {
                const DataModel::ToothStages stages = tooth->getStages();

                std::map<int, DataModel::StagingKeyPoint>& keyPoints = keyPointsByTooth[toothId];
                MR::AffineXf3f startXf;
                if ( keyPoints.contains( params.startStage ) )
                {
                    startXf = keyPoints[params.startStage].xf;
                }
                else
                {
                    startXf = stages.getInitialXf();
                }

                int requiredStagesCount =
                    static_cast<int>( std::ceil( ( DataModel::findStageNumberRequirementBetweenToothTransforms(
                        tooth, startXf, stages.getFinalXf(), stageRestrictions[toothId], params.motionType ) ) ) );
                MR::AffineXf3f endXf = TeethTransforms::filterMotionFromTransform(
                    stages.getFinalXf(), startXf, tooth, params.motionType );

                keyPoints.emplace( stageWhenAnteriorsStart, strategyKeyPoint( startXf ) );
                keyPoints.emplace( stageWhenAnteriorsStart + requiredStagesCount, strategyKeyPoint( endXf ) );
            }
        }
    }

    if ( params.motionType == DataModel::ToothMotionType::Translation ||
         params.motionType == DataModel::ToothMotionType::Rotation )
    {
        sFillKeyPointsToTheFinalPosition( jawPair, keyPointsByTooth, params.speed );
    }

    sInsertKeyPointsToDataModel( jawPair, keyPointsByTooth );
}

void sMakeFrogIterationForTeethGroup(
    std::vector<std::shared_ptr<DataModel::Tooth>> teeth,
    const StagingStrategies::FrogDistalizationStrategyParams& params, int& startStage,
    std::map<ToothID, int>& stagesToGoByTooth,
    DentalContainer<std::map<int, DataModel::StagingKeyPoint>>& keyPointsByTooth, bool tillFinish )
{
    int maxStageCountInGroup = 0;
    for ( const auto& tooth : teeth )
    {
        const ToothID toothId = tooth->getToothID();
        if ( !tillFinish && params.iterationStageCount <= stagesToGoByTooth[toothId] )
        {
            maxStageCountInGroup = params.iterationStageCount;
            break;
        }
        else
        {
            maxStageCountInGroup = std::max( maxStageCountInGroup, stagesToGoByTooth[toothId] );
        }
    }

    if ( maxStageCountInGroup > 0 )
    {
        for ( const auto& tooth : teeth )
        {
            const ToothID toothId = tooth->getToothID();
            auto& stages = tooth->getStages();

            if ( stagesToGoByTooth[toothId] <= 0 )
            {
                continue;
            }

            // first keypoint
            std::map<int, DataModel::StagingKeyPoint>& keyPoints = keyPointsByTooth[toothId];

            MR::AffineXf3f currentXf;
            if ( keyPoints.empty() )
            {
                currentXf = stages.getInitialXf();
            }
            else
            {
                currentXf = keyPoints.rbegin()->second.xf;
            }

            // first keypoint
            if ( startStage > 0 )
            {
                keyPoints.emplace( startStage, strategyKeyPoint( currentXf ) );
            }

            // second keypoint
            MR::AffineXf3f xf;

            MR::AffineXf3f endXf =
                TeethTransforms::filterMotionFromTransform( stages.getFinalXf(), currentXf, tooth, params.motionType );

            int stagesToGoThisIteration = 0;
            if ( maxStageCountInGroup < stagesToGoByTooth[toothId] )
            {
                stagesToGoThisIteration = maxStageCountInGroup;

                const float d1 = static_cast<float>( stagesToGoThisIteration );
                const float d2 = static_cast<float>( stagesToGoByTooth[toothId] );
                const float w = d1 / d2;
                xf = MR::Quaternionf::slerp( currentXf, endXf, w, tooth->getOrigin() );

                stagesToGoByTooth[toothId] -= stagesToGoThisIteration;
            }
            else
            {
                stagesToGoThisIteration = stagesToGoByTooth[toothId];
                stagesToGoByTooth[toothId] = 0;

                xf = endXf;
            }

            keyPoints.emplace( startStage + stagesToGoThisIteration, strategyKeyPoint( xf ) );
        }

        startStage += maxStageCountInGroup;
    }
}

} // namespace

namespace StagingStrategies
{

void applySimpleStrategy(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, const CommonStrategyParams& params )
{
    assert( jawPair );
    if ( !jawPair )
    {
        Logs::error( "Failed to find jaw pair for empty stage creation" );
        return;
    }

    (void)DataModel::StageController::instance().switchTo(
        DataModel::StageController::instance().getInitial() ); // TODO: process potential error

    const DentalContainer<DataModel::ClinicalRestriction>& stageRestrictions = jawPair->getStageRestrictions();

    DentalContainer<std::map<int, DataModel::StagingKeyPoint>> keyPointsByTooth;

    for ( const auto toothId : DataModel::getTeethIds( jawPair, jawType ) )
    {
        if ( DataModel::isToothMovable( jawPair, toothId ) )
        {
            if ( stageRestrictions.index()[toothId] )
            {
                std::map<int, DataModel::StagingKeyPoint> keyPoints;
                keyPointsByTooth[toothId] = keyPoints;
            }
        }
        else
        {
            DataModel::resetToothStages( jawPair, toothId, false );
        }
    }

    keyPointsByTooth = sFillKeyPointsBeforeStartStageFromDataModel( jawPair, keyPointsByTooth, params.startStage );

    int finalStageIndex = 0;
    for ( const auto& it : keyPointsByTooth )
    {
        const std::map<int, DataModel::StagingKeyPoint>& keyPoints = it.value();

        if ( !keyPoints.empty() )
        {
            finalStageIndex = std::max( finalStageIndex, keyPoints.rbegin()->first );
        }
    }

    if ( params.speed == StagingStrategies::StagingSpeed::Maximum )
    {
        for ( auto it : keyPointsByTooth )
        {
            std::map<int, DataModel::StagingKeyPoint>& keyPoints = it.value();
            const ToothID& toothId = it.id();
            auto tooth = DataModel::getTooth( jawPair, toothId );

            if ( tooth && stageRestrictions.index()[toothId] && !keyPoints.empty() )
            {
                MR::AffineXf3f currentXf = keyPoints.rbegin()->second.xf;
                keyPoints.emplace( finalStageIndex, strategyKeyPoint( currentXf ) );

                int requiredStagesCount =
                    static_cast<int>( std::ceil( ( DataModel::findStageNumberRequirementBetweenToothTransforms(
                        tooth, currentXf, tooth->getStages().getFinalXf(), stageRestrictions[toothId],
                        params.motionType ) ) ) );

                MR::AffineXf3f endXf = TeethTransforms::filterMotionFromTransform(
                    tooth->getStages().getFinalXf(), currentXf, tooth, params.motionType );

                keyPoints.emplace( finalStageIndex + requiredStagesCount, strategyKeyPoint( endXf ) );
            }
        }
    }
    else if ( params.speed == StagingStrategies::StagingSpeed::Average )
    {
        int maxRequiredStagesCount = 0;
        for ( auto it : keyPointsByTooth )
        {
            std::map<int, DataModel::StagingKeyPoint>& keyPoints = it.value();
            const ToothID& toothId = it.id();
            auto tooth = DataModel::getTooth( jawPair, toothId );

            if ( tooth && stageRestrictions.index()[toothId] && !keyPoints.empty() )
            {
                MR::AffineXf3f currentXf = keyPoints.rbegin()->second.xf;

                int requiredStagesCount =
                    static_cast<int>( std::ceil( ( DataModel::findStageNumberRequirementBetweenToothTransforms(
                        tooth, currentXf, tooth->getStages().getFinalXf(), stageRestrictions[toothId],
                        params.motionType ) ) ) );

                maxRequiredStagesCount = std::max( maxRequiredStagesCount, requiredStagesCount );
            }
        }

        for ( auto it : keyPointsByTooth )
        {
            std::map<int, DataModel::StagingKeyPoint>& keyPoints = it.value();
            const ToothID& toothId = it.id();
            auto tooth = DataModel::getTooth( jawPair, toothId );

            if ( tooth && stageRestrictions.index()[toothId] && !keyPoints.empty() )
            {
                MR::AffineXf3f currentXf = keyPoints.rbegin()->second.xf;
                keyPoints.emplace( finalStageIndex, strategyKeyPoint( currentXf ) );

                MR::AffineXf3f endXf = TeethTransforms::filterMotionFromTransform(
                    tooth->getStages().getFinalXf(), currentXf, tooth, params.motionType );

                keyPoints.emplace( finalStageIndex + maxRequiredStagesCount, strategyKeyPoint( endXf ) );
            }
        }
    }

    sFillKeyPointsToTheFinalPosition( jawPair, keyPointsByTooth, params.speed );

    sInsertKeyPointsToDataModel( jawPair, keyPointsByTooth );

    TeethIPRUtils::rearrangeIPRForNewPlan( *jawPair, jawType );
    initStageController( jawPair );
}

void applyDistalizationStrategy(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, const DistalizationStrategyParams& params )
{
    assert( jawPair );
    if ( !jawPair )
    {
        Logs::error( "Failed to find jaw pair for empty stage creation" );
        return;
    }

    (void)DataModel::StageController::instance().switchTo(
        DataModel::StageController::instance().getInitial() ); // TODO: process potential error

    if ( params.quadrantWise )
    {
        sApplyDistalizationStrategyByQuadrants( jawPair, params, jawType );
    }
    else
    {
        sApplyDistalizationStrategyByJaws( jawPair, params, jawType );
    }

    TeethIPRUtils::rearrangeIPRForNewPlan( *jawPair, jawType );
    initStageController( jawPair );
}

void applyFrogDistalizationStrategy(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, const FrogDistalizationStrategyParams& params )
{
    assert( jawPair );
    if ( !jawPair )
    {
        Logs::error( "Failed to find jaw pair for empty stage creation" );
        return;
    }

    (void)DataModel::StageController::instance().switchTo(
        DataModel::StageController::instance().getInitial() ); // TODO: process potential error

    const DentalContainer<DataModel::ClinicalRestriction>& stageRestrictions = jawPair->getStageRestrictions();

    DentalContainer<std::map<int, DataModel::StagingKeyPoint>> keyPointsByTooth;

    for ( const auto toothId : DataModel::getTeethIds( jawPair, jawType ) )
    {
        if ( DataModel::isToothMovable( jawPair, toothId ) )
        {
            if ( stageRestrictions.index()[toothId] )
            {
                std::map<int, DataModel::StagingKeyPoint> keyPoints;
                keyPointsByTooth[toothId] = keyPoints;
            }
        }
        else
        {
            DataModel::resetToothStages( jawPair, toothId, false );
        }
    }

    keyPointsByTooth = sFillKeyPointsBeforeStartStageFromDataModel( jawPair, keyPointsByTooth, params.startStage );

    const auto& quadrants = ( jawType == JawType::Upper ) ? DataModel::upperQuadrants : DataModel::lowerQuadrants;
    for ( auto quadrant : quadrants )
    {
        // prepare molars
        DentalBitset molars = DentalBitset::Presets::quadrantTeeth( quadrant ) & DentalBitset::Presets::molarTeeth();

        std::vector<std::shared_ptr<DataModel::Tooth>> existingMolars;
        for ( const auto toothId : molars )
        {
            const auto tooth = DataModel::getTooth( jawPair, toothId );

            if ( tooth && DataModel::isToothMovable( jawPair, toothId ) && stageRestrictions.index()[toothId] )
            {
                existingMolars.emplace_back( tooth );
            }
        }

        // prepare premolars
        DentalBitset premolars =
            DentalBitset::Presets::quadrantTeeth( quadrant ) & DentalBitset::Presets::premolarTeeth();

        std::vector<std::shared_ptr<DataModel::Tooth>> existingPremolars;
        for ( const auto toothId : premolars )
        {
            const auto tooth = DataModel::getTooth( jawPair, toothId );

            if ( tooth && DataModel::isToothMovable( jawPair, toothId ) && stageRestrictions.index()[toothId] )
            {
                existingPremolars.emplace_back( tooth );
            }
        }

        // compute stages count required to reach final position for all teeth
        std::map<ToothID, int> stagesToGoByTooth;
        for ( const auto& teeth : { existingMolars, existingPremolars } )
        {
            for ( const auto& tooth : teeth )
            {
                const ToothID toothId = tooth->getToothID();
                const DataModel::ToothStages stages = tooth->getStages();
                std::map<int, DataModel::StagingKeyPoint>& keyPoints = keyPointsByTooth[toothId];

                MR::AffineXf3f startXf;
                if ( keyPoints.contains( params.startStage ) )
                {
                    startXf = keyPoints[params.startStage].xf;
                }
                else
                {
                    startXf = stages.getInitialXf();
                }

                int requiredStagesCount =
                    static_cast<int>( std::ceil( ( DataModel::findStageNumberRequirementBetweenToothTransforms(
                        tooth, startXf, stages.getFinalXf(), stageRestrictions[toothId], params.motionType ) ) ) );

                stagesToGoByTooth[toothId] = requiredStagesCount;
            }
        }

        auto posteriorsReachedFinal = [&stagesToGoByTooth]( bool checkPremolarMolar, bool checkMolar )
        {
            for ( const auto& [toothId, stagesToGo] : stagesToGoByTooth )
            {
                if ( stagesToGo > 0 )
                {
                    if ( ( checkMolar && toothId.isMolar() ) || ( checkPremolarMolar && toothId.isPremolar() ) )
                    {
                        return false;
                    }
                }
            }

            return true;
        };

        int startStage = params.startStage;
        while ( !posteriorsReachedFinal( true, true ) )
        {
            sMakeFrogIterationForTeethGroup(
                existingMolars, params, startStage, stagesToGoByTooth, keyPointsByTooth,
                posteriorsReachedFinal( true, false ) );
            sMakeFrogIterationForTeethGroup(
                existingPremolars, params, startStage, stagesToGoByTooth, keyPointsByTooth,
                posteriorsReachedFinal( false, true ) );
        }
    }

    for ( auto quadrant : quadrants )
    {
        // prepare anteriors
        DentalBitset anteriors =
            DentalBitset::Presets::quadrantTeeth( quadrant ) & DentalBitset::Presets::anteriorTeeth();

        std::vector<std::shared_ptr<DataModel::Tooth>> existingAnteriors;
        for ( const auto toothId : anteriors )
        {
            const auto tooth = DataModel::getTooth( jawPair, toothId );

            if ( tooth && DataModel::isToothMovable( jawPair, toothId ) && stageRestrictions.index()[toothId] )
            {
                existingAnteriors.emplace_back( tooth );
            }
        }

        // prepare posteriors
        DentalBitset setToChooseFrom = params.quadrantWise
            ? DentalBitset::Presets::quadrantTeeth( quadrant )
            : DentalBitset::Presets::jawTeeth( fromQuadrant( quadrant ) );
        DentalBitset posteriors = setToChooseFrom & DentalBitset::Presets::posteriorTeeth();

        int finalPosteriorStageIndex = 0;
        for ( const auto& it : keyPointsByTooth )
        {
            const ToothID& toothId = it.id();
            std::map<int, DataModel::StagingKeyPoint> keyPoints = it.value();

            if ( posteriors[toothId] && !keyPoints.empty() )
            {
                finalPosteriorStageIndex = std::max( finalPosteriorStageIndex, keyPoints.rbegin()->first );
            }
        }

        // fill stages for anteriors
        for ( const auto& tooth : existingAnteriors )
        {
            const ToothID toothId = tooth->getToothID();
            const auto& stages = tooth->getStages();

            std::map<int, DataModel::StagingKeyPoint>& keyPoints = keyPointsByTooth[toothId];

            MR::AffineXf3f startXf;
            if ( keyPoints.contains( params.startStage ) )
            {
                startXf = keyPoints[params.startStage].xf;
            }
            else
            {
                startXf = stages.getInitialXf();
            }

            int requiredStagesCount =
                static_cast<int>( std::ceil( ( DataModel::findStageNumberRequirementBetweenToothTransforms(
                    tooth, startXf, stages.getFinalXf(), stageRestrictions[toothId], params.motionType ) ) ) );
            MR::AffineXf3f endXf =
                TeethTransforms::filterMotionFromTransform( stages.getFinalXf(), startXf, tooth, params.motionType );

            keyPoints[finalPosteriorStageIndex] = strategyKeyPoint( startXf );
            keyPoints[finalPosteriorStageIndex + requiredStagesCount] = strategyKeyPoint( endXf );
        }
    }

    if ( params.motionType == DataModel::ToothMotionType::Translation ||
         params.motionType == DataModel::ToothMotionType::Rotation )
    {
        sFillKeyPointsToTheFinalPosition( jawPair, keyPointsByTooth, params.speed );
    }

    sInsertKeyPointsToDataModel( jawPair, keyPointsByTooth );

    TeethIPRUtils::rearrangeIPRForNewPlan( *jawPair, jawType );
    initStageController( jawPair );
}

} // namespace StagingStrategies
