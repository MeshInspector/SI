#include "FinalPosTools.h"

#include "SmileInspectorCommonPlugins/AppStatePlugin.h"

#include "DentalGeometry/IPContactsRedistribution.h"
#include "DentalGeometry/TeethContacts.h"
#include "DentalGeometry/TeethPositioning.h"

#include "DataModel/TeethTransforms.h"

#include "MRViewer/MRAppendHistory.h"

namespace
{

// history
class RedistributeActionFinePos : public FinalPosTools::HistoryActionFinePos
{
public:
    RedistributeActionFinePos( FinalPosTools::User& plugin, const DentalBitset& tids )
      : FinalPosTools::HistoryActionFinePos( plugin, tids ) {};
    virtual std::string name() const override { return "Redistribute"; };
};

class CloseDiastemaActionFinePos : public FinalPosTools::HistoryActionFinePos
{
public:
    CloseDiastemaActionFinePos( FinalPosTools::User& plugin, const DentalBitset& tids )
      : FinalPosTools::HistoryActionFinePos( plugin, tids ) {};
    virtual std::string name() const override { return "Close diastema"; };
};

class LevelingPostProcessing : public FinalPosTools::HistoryActionFinePos
{
public:
    LevelingPostProcessing( FinalPosTools::User& plugin, const DentalBitset& tids )
      : FinalPosTools::HistoryActionFinePos( plugin, tids ) {};
    virtual std::string name() const override { return "Leveling"; };
};

class ArchShapeActionFinePos : public FinalPosTools::HistoryActionFinePos
{
public:
    ArchShapeActionFinePos(
        FinalPosTools::User& plugin, const DentalBitset& tids, ArchUtils::MovementType movementType )
      : FinalPosTools::HistoryActionFinePos( plugin, tids ), movementType_( movementType ) {};
    virtual std::string name() const override
    {
        switch ( movementType_ )
        {
        case ArchUtils::MovementType::Rotation:
            return "Rotate to arch";
        case ArchUtils::MovementType::Translation:
            return "Translate to arch";
        default:
            return "Arch shape";
        }
    };
private:
    ArchUtils::MovementType movementType_;
};

class ArchExpansionActionFinePos : public FinalPosTools::HistoryActionFinePos
{
public:
    ArchExpansionActionFinePos( FinalPosTools::User& plugin, const DentalBitset& tids, const float distance )
      : FinalPosTools::HistoryActionFinePos( plugin, tids ), distance_( distance ) {};
    virtual std::string name() const override { return distance_ < 0.f ? "Shrink arch" : "Expand arch"; };
private:
    float distance_;
};

void levelTeeth(
    FinalPosTools::User& plugin, const ToothID id, const FinalPosTools::FinalPosToolsParams& params,
    const std::map<ToothID, float>& teethLevels )
{
    const auto jawPair = DataModel::getActiveJawPair();
    const auto teeth = DataModel::getTeeth( jawPair, id.jawType() );
    const auto liftedTransforms = TeethPositioning::level(
        teeth, FinalPosTools::movableTeeth( id.jawType(), params ), FinalPosTools::finalTransforms( teeth ), id,
        teethLevels, DataModel::getJawOcclusalDirectionLocal( jawPair, id.jawType() ) );
    if ( liftedTransforms.empty() )
        return;

    if ( params.writeHistory )
        MR::AppendHistory<LevelingPostProcessing>( plugin, DataModel::getTeethIds( jawPair, id.jawType() ) );
    AppState::changeTeethXfWithGroupingXfSignals( teeth, liftedTransforms, true );
    TeethTransforms::updateTeethFinalTransformsInDataModel( jawPair, liftedTransforms );
}

} // namespace

namespace FinalPosTools
{

DentalBitset movableTeeth( const JawType jawType, const FinalPosToolsParams& params )
{
    auto movable = DataModel::getTeethIdsMovableInFinePos( DataModel::getActiveJawPair(), jawType );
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
    const int initialStageIndex = DataModel::StageController::instance().getInitial().index;
    DentalContainer<MR::AffineXf3f> transforms;
    for ( const auto& tooth : teeth )
        transforms[tooth.id()] = DataModel::calcToothStageTransform( *tooth, initialStageIndex );
    return transforms;
}

void Redistribute(
    const IPContactsRedistribution::DirectionType& directionType, User& plugin, JawType jawType,
    const FinalPosToolsParams& params )
{
    const auto jawPair = DataModel::getActiveJawPair();
    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    auto movable = movableTeeth( jawType, params );
    if ( params.fixMidLine )
        movable = movable & TeethPositioning::withoutMidlineTeeth( teeth.index() );
    if ( movable.empty() )
    {
        Logs::info( "Redistribute: no movable teeth on the {} jaw", toString( jawType ) );
        return;
    }

    auto transforms = finalTransforms( teeth );
    if ( params.writeHistory )
        MR::AppendHistory<RedistributeActionFinePos>( plugin, DataModel::getTeethIds( jawPair, jawType ) );

    IPContactsRedistribution::redistribute(
        teeth, movable, transforms, IPContactsRedistribution::directions( directionType, teeth, transforms ),
        TeethContacts::ContactMeasurer::atTreatmentEnd( *jawPair ) );
    TeethTransforms::updateTeethFinalTransformsInDataModel( jawPair, transforms );
    updateTeethXf();
    Logs::info( "Redistribute done. DirectionType = {}", magic_enum::enum_name( directionType ) );
}

void redistribute(
    const IPContactsRedistribution::DirectionType& directionType, const JawType jawType, User& plugin,
    const FinalPosToolsParams& params )
{
    if ( const auto& jaw = DataModel::getJaw( DataModel::getActiveJawPair(), jawType ) )
    {
        Redistribute( directionType, plugin, jawType, params );
    }
}

void redistribute(
    const IPContactsRedistribution::DirectionType& directionType, User& plugin, const FinalPosToolsParams& params )
{
    for ( const auto& jawType : DataModel::getActiveJawTypes() )
    {
        redistribute( directionType, jawType, plugin, params );
    }
}

void leveling( User& plugin, ToothID id, const FinalPosToolsParams& params )
{
    levelTeeth( plugin, id, params, TeethPositioning::configuredTeethLevels() );
}

void levelingCentralIncisors( User& plugin, const FinalPosToolsParams& params )
{
    for ( const auto& jawType : DataModel::getActiveJawTypes() )
    {
        const auto jawPair = DataModel::getActiveJawPair();
        auto teeth = DataModel::getTeeth( jawPair, jawType );

        const auto [id, nextId] = TeethPositioning::midlineTeeth( teeth.index() );
        if ( !id.isValid() || !nextId.isValid() )
        {
            Logs::info(
                "Leveling Central Incisors: no pair of teeth around the midline on the {} jaw", toString( jawType ) );
            continue;
        }

        const std::map<ToothID, float> teethLevels{ { id, 0.f }, { nextId, 0.f } };

        levelTeeth(
            plugin, id, { .writeHistory = params.writeHistory, .teethRegion = params.teethRegion }, teethLevels );
    }
}

void CloseDiastema( User& plugin, JawType jawType, const FinalPosToolsParams& toolsParams )
{
    const auto jawPair = DataModel::getActiveJawPair();
    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    const auto movable = movableTeeth( jawType, toolsParams );

    // close the diastema between the same teeth that are fixed by the midline lock in the redistribution
    const auto [id, nextId] = TeethPositioning::midlineTeeth( teeth.index() );
    if ( !id.isValid() || !nextId.isValid() )
    {
        Logs::info( "Close diastema: no pair of teeth around the midline on the {} jaw", toString( jawType ) );
        return;
    }

    auto transforms = finalTransforms( teeth );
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

    if ( toolsParams.writeHistory )
        MR::AppendHistory<CloseDiastemaActionFinePos>( plugin, DataModel::getTeethIds( jawPair, jawType ) );

    TeethTransforms::updateTeethFinalTransformsInDataModel( jawPair, transforms );
    updateTeethXf();
    Logs::info( "Close diastema done." );
}

void closeDiastema( const JawType jawType, User& plugin, const FinalPosToolsParams& params )
{
    if ( const auto& jaw = DataModel::getJaw( DataModel::getActiveJawPair(), jawType ) )
    {
        CloseDiastema( plugin, jawType, params );
    }
}

void closeDiastema( User& plugin, const FinalPosToolsParams& params )
{
    for ( const auto& jawType : DataModel::getActiveJawTypes() )
    {
        closeDiastema( jawType, plugin, params );
    }
}

// Arch based tools

void placeTeethByArch(
    User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<IArchForm>& archForm,
    const JawType jawType, const ArchUtils::MovementType movementType, const FinalPosToolsParams& params )
{
    if ( !jawPair )
        return;

    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    const auto movable = movableTeeth( jawType, params );
    if ( movable.empty() )
        return;

    if ( !archForm )
    {
        Logs::error( "PlaceTeethByArch arch form object is empty." );
        return;
    }

    auto transforms = finalTransforms( teeth );
    if ( params.writeHistory )
        MR::AppendHistory<ArchShapeActionFinePos>( plugin, movable, movementType );

    TeethPositioning::placeOnArch( teeth, movable, transforms, archForm, movementType );
    TeethTransforms::updateTeethFinalTransformsInDataModel( jawPair, transforms );
    updateTeethXf();
    Logs::info( "Place-Teeth-By-Arch done." );
}

void placeTeethByArch(
    User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<IArchForm>& archForm,
    const ArchUtils::MovementType movementType, const FinalPosToolsParams& params )
{
    // Whether a jaw is shown is no business of a tool: what it works on is what the caller asks for
    for ( const auto& jaw : DataModel::getJaws( jawPair ) )
    {
        if ( jaw )
            placeTeethByArch( plugin, jawPair, archForm, jaw->getJawType(), movementType, params );
    }
}

void expandArch(
    User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const float distance,
    const TeethPositioning::ArchExpansionMode mode, const FinalPosToolsParams& params )
{
    if ( !jawPair )
        return;

    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    const auto movable = movableTeeth( jawType, params );
    if ( movable.empty() || distance == 0.f )
        return;

    auto transforms = finalTransforms( teeth );
    const auto occlusalDir = DataModel::getJawOcclusalDirectionLocal( jawPair, jawType );
    const auto distances = TeethPositioning::archExpansionDistances(
        teeth, movable, transforms, occlusalDir, distance, mode, jawPair->getTreatmentRestrictions() );
    if ( distances.empty() )
        return;

    if ( params.writeHistory )
        MR::AppendHistory<ArchExpansionActionFinePos>( plugin, distances.index(), distance );

    TeethPositioning::expandArch( teeth, distances, transforms, occlusalDir );
    TeethTransforms::updateTeethFinalTransformsInDataModel( jawPair, transforms );
    updateTeethXf();
    Logs::info( "Arch expansion by {} mm done. Mode = {}", distance, magic_enum::enum_name( mode ) );
}

// history
void HistoryActionFinePos::action( Type type )
{
    DentalBitset changedIds = SI::HistoryActions::TeethFinalXfChanged::action_();
    plugin_.updateAfterHistory( changedIds.empty() ? nullptr : &changedIds );
    PonticStagesChanged::action( type );
}

void updateTeethXf()
{
    const auto& jawPair = DataModel::getActiveJawPair();

    // collect transforms on final stage
    DentalContainer<MR::AffineXf3f> transforms;
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair ) )
    {
        if ( DataModel::isToothMovable( jawPair, tooth->getToothID() ) )
            transforms[tooth->getToothID()] = tooth->getStages().getFinalXf();
    }

    AppState::changeTeethXfWithGroupingXfSignals( DataModel::getTeeth( jawPair ), transforms, true );
}

} // namespace FinalPosTools
