#include "FinalPosTools.h"

#include "DataModelUtils/FinalPos/FinalPosTools.h"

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

// History, when asked for, is written by @p History before teeth change
template <typename History>
FinalPos::ToolParams sToolParams( FinalPosTools::User& plugin, const FinalPosTools::FinalPosToolsParams& params )
{
    FinalPos::ToolParams toolParams{ .fixMidLine = params.fixMidLine, .teethRegion = params.teethRegion };
    if ( params.writeHistory )
        toolParams.beforeChange = [&plugin]( const DentalBitset& tids )
        {
            MR::AppendHistory<History>( plugin, tids );
        };
    return toolParams;
}

} // namespace

namespace FinalPosTools
{

void redistribute(
    const IPContactsRedistribution::DirectionType& directionType, const JawType jawType, User& plugin,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const FinalPosToolsParams& params )
{
    FinalPos::redistribute( jawPair, directionType, jawType, sToolParams<RedistributeActionFinePos>( plugin, params ) );
}

void redistribute(
    const IPContactsRedistribution::DirectionType& directionType, User& plugin,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const FinalPosToolsParams& params )
{
    FinalPos::redistribute( jawPair, directionType, sToolParams<RedistributeActionFinePos>( plugin, params ) );
}

void leveling(
    User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair, ToothID id, const FinalPosToolsParams& params )
{
    FinalPos::leveling( jawPair, id, sToolParams<LevelingPostProcessing>( plugin, params ) );
}

void levelingCentralIncisors(
    User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair, const FinalPosToolsParams& params )
{
    FinalPos::levelingCentralIncisors( jawPair, sToolParams<LevelingPostProcessing>( plugin, params ) );
}

void closeDiastema(
    const JawType jawType, User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const FinalPosToolsParams& params )
{
    FinalPos::closeDiastema( jawPair, jawType, sToolParams<CloseDiastemaActionFinePos>( plugin, params ) );
}

void closeDiastema(
    User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair, const FinalPosToolsParams& params )
{
    FinalPos::closeDiastema( jawPair, sToolParams<CloseDiastemaActionFinePos>( plugin, params ) );
}

// Arch based tools

void placeTeethByArch(
    User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<IArchForm>& archForm,
    const JawType jawType, const ArchUtils::MovementType movementType, const FinalPosToolsParams& params )
{
    if ( !jawPair )
        return;

    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    const auto movable = FinalPos::movableTeeth( jawPair, jawType, { .teethRegion = params.teethRegion } );
    if ( movable.empty() )
        return;

    if ( !archForm )
    {
        Logs::error( "PlaceTeethByArch arch form object is empty." );
        return;
    }

    auto transforms = FinalPos::finalTransforms( teeth );
    if ( params.writeHistory )
        MR::AppendHistory<ArchShapeActionFinePos>( plugin, movable, movementType );

    TeethPositioning::placeOnArch( teeth, movable, transforms, archForm, movementType );
    TeethTransforms::updateTeethFinalTransformsInDataModel( jawPair, transforms );
    FinalPos::updateTeethXf( jawPair );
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
    const auto movable = FinalPos::movableTeeth( jawPair, jawType, { .teethRegion = params.teethRegion } );
    if ( movable.empty() || distance == 0.f )
        return;

    auto transforms = FinalPos::finalTransforms( teeth );
    const auto occlusalDir = DataModel::getJawOcclusalDirectionLocal( jawPair, jawType );
    const auto distances = TeethPositioning::archExpansionDistances(
        teeth, movable, transforms, occlusalDir, distance, mode, jawPair->getTreatmentRestrictions() );
    if ( distances.empty() )
        return;

    if ( params.writeHistory )
        MR::AppendHistory<ArchExpansionActionFinePos>( plugin, distances.index(), distance );

    TeethPositioning::expandArch( teeth, distances, transforms, occlusalDir );
    TeethTransforms::updateTeethFinalTransformsInDataModel( jawPair, transforms );
    FinalPos::updateTeethXf( jawPair );
    Logs::info( "Arch expansion by {} mm done. Mode = {}", distance, magic_enum::enum_name( mode ) );
}

// history
void HistoryActionFinePos::action( Type type )
{
    DentalBitset changedIds = SI::HistoryActions::TeethFinalXfChanged::action_();
    plugin_.updateAfterHistory( changedIds.empty() ? nullptr : &changedIds );
    PonticStagesChanged::action( type );
}

} // namespace FinalPosTools
