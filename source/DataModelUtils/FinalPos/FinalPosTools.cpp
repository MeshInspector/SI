#include "FinalPosTools.h"

#include "DataModelUtils/TeethXf.h"

#include "DentalGeometry/IPContactsRedistribution.h"
#include "DentalGeometry/TeethContacts.h"
#include "DentalGeometry/TeethPositioning.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/TeethTransforms.h"

#include <magic_enum/magic_enum.hpp>

#include <map>

namespace
{

void sBeforeChange( const FinalPos::ToolParams& params, const DentalBitset& tids )
{
    if ( params.beforeChange )
        params.beforeChange( tids );
}

void sLevelTeeth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID id, const FinalPos::ToolParams& params,
    const std::map<ToothID, float>& teethLevels )
{
    const auto teeth = DataModel::getTeeth( jawPair, id.jawType() );
    const auto liftedTransforms = TeethPositioning::level(
        teeth, FinalPos::movableTeeth( jawPair, id.jawType(), params ), FinalPos::finalTransforms( teeth ), id,
        teethLevels, DataModel::getJawOcclusalDirectionLocal( jawPair, id.jawType() ) );
    if ( liftedTransforms.empty() )
        return;

    sBeforeChange( params, DataModel::getTeethIds( jawPair, id.jawType() ) );
    TeethXf::setTeethXf( teeth, liftedTransforms, true );
    TeethTransforms::updateTeethFinalTransformsInDataModel( jawPair, liftedTransforms );
}

void sRedistribute(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const IPContactsRedistribution::DirectionType& directionType,
    const JawType jawType, const FinalPos::ToolParams& params )
{
    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    auto movable = FinalPos::movableTeeth( jawPair, jawType, params );
    if ( params.fixMidLine )
        movable = movable & TeethPositioning::withoutMidlineTeeth( teeth.index() );
    if ( movable.empty() )
    {
        Logs::info( "Redistribute: no movable teeth on the {} jaw", toString( jawType ) );
        return;
    }

    auto transforms = FinalPos::finalTransforms( teeth );
    sBeforeChange( params, DataModel::getTeethIds( jawPair, jawType ) );

    IPContactsRedistribution::redistribute(
        teeth, movable, transforms, IPContactsRedistribution::directions( directionType, teeth, transforms ),
        TeethContacts::ContactMeasurer::atTreatmentEnd( *jawPair ) );
    TeethTransforms::updateTeethFinalTransformsInDataModel( jawPair, transforms );
    FinalPos::updateTeethXf( jawPair );
    Logs::info( "Redistribute done. DirectionType = {}", magic_enum::enum_name( directionType ) );
}

void sCloseDiastema(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const FinalPos::ToolParams& toolParams )
{
    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    const auto movable = FinalPos::movableTeeth( jawPair, jawType, toolParams );

    // close the diastema between the same teeth that are fixed by the midline lock in the redistribution
    const auto [id, nextId] = TeethPositioning::midlineTeeth( teeth.index() );
    if ( !id.isValid() || !nextId.isValid() )
    {
        Logs::info( "Close diastema: no pair of teeth around the midline on the {} jaw", toString( jawType ) );
        return;
    }

    auto transforms = FinalPos::finalTransforms( teeth );
    const IPContactsRedistribution::CloseDiastemaParams params{
        .tooth = teeth[id],
        .nextTooth = teeth[nextId],
        .toothMovable = movable[id],
        .nextToothMovable = movable[nextId],
        .occlusalDir = DataModel::getJawOcclusalDirectionLocal( jawPair, jawType ),
        .measureContact = TeethContacts::ContactMeasurer::atTreatmentEnd( *jawPair ),
        .maxIterations = MLHelpers::getConfig<int, "technical.IPContactsRedistribution.maxTries">(),
        .precision = MLHelpers::getConfig<float, "technical.IPContactsRedistribution.precision">() };

    if ( !IPContactsRedistribution::closeDiastema( params, transforms ) )
        return;

    sBeforeChange( toolParams, DataModel::getTeethIds( jawPair, jawType ) );

    TeethTransforms::updateTeethFinalTransformsInDataModel( jawPair, transforms );
    FinalPos::updateTeethXf( jawPair );
    Logs::info( "Close diastema done." );
}

} // namespace

namespace FinalPos
{

DentalBitset movableTeeth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const ToolParams& params )
{
    auto movable = DataModel::getTeethIdsMovableInFinePos( jawPair, jawType );
    if ( params.teethRegion )
        movable = movable & *params.teethRegion;
    return movable;
}

DentalContainer<MR::AffineXf3f> finalTransforms( const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth )
{
    DentalContainer<MR::AffineXf3f> transforms;
    for ( const auto& tooth : teeth )
        transforms[tooth.id()] = ( *tooth )->getStages().getFinalXf();
    return transforms;
}

DentalContainer<MR::AffineXf3f> initialTransforms( const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth )
{
    DentalContainer<MR::AffineXf3f> transforms;
    for ( const auto& tooth : teeth )
        transforms[tooth.id()] = ( *tooth )->getStages().getInitialXf();
    return transforms;
}

void redistribute(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const IPContactsRedistribution::DirectionType& directionType,
    const JawType jawType, const ToolParams& params )
{
    if ( DataModel::getJaw( jawPair, jawType ) )
        sRedistribute( jawPair, directionType, jawType, params );
}

void redistribute(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const IPContactsRedistribution::DirectionType& directionType,
    const ToolParams& params )
{
    for ( const auto& jawType : DataModel::getJawTypes( jawPair ) )
        redistribute( jawPair, directionType, jawType, params );
}

void closeDiastema(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const ToolParams& params )
{
    if ( DataModel::getJaw( jawPair, jawType ) )
        sCloseDiastema( jawPair, jawType, params );
}

void closeDiastema( const std::shared_ptr<DataModel::JawPair>& jawPair, const ToolParams& params )
{
    for ( const auto& jawType : DataModel::getJawTypes( jawPair ) )
        closeDiastema( jawPair, jawType, params );
}

void levelingCentralIncisors( const std::shared_ptr<DataModel::JawPair>& jawPair, const ToolParams& params )
{
    for ( const auto& jawType : DataModel::getJawTypes( jawPair ) )
    {
        auto teeth = DataModel::getTeeth( jawPair, jawType );

        const auto [id, nextId] = TeethPositioning::midlineTeeth( teeth.index() );
        if ( !id.isValid() || !nextId.isValid() )
        {
            Logs::info(
                "Leveling Central Incisors: no pair of teeth around the midline on the {} jaw", toString( jawType ) );
            continue;
        }

        const std::map<ToothID, float> teethLevels{ { id, 0.f }, { nextId, 0.f } };
        sLevelTeeth(
            jawPair, id, { .teethRegion = params.teethRegion, .beforeChange = params.beforeChange }, teethLevels );
    }
}

void leveling( const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID id, const ToolParams& params )
{
    sLevelTeeth( jawPair, id, params, TeethPositioning::configuredTeethLevels() );
}

void updateTeethXf( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    // collect transforms on final stage
    DentalContainer<MR::AffineXf3f> transforms;
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair ) )
    {
        if ( DataModel::isToothMovable( jawPair, tooth->getToothID() ) )
            transforms[tooth->getToothID()] = tooth->getStages().getFinalXf();
    }

    TeethXf::setTeethXf( DataModel::getTeeth( jawPair ), transforms, true );
}

} // namespace FinalPos
