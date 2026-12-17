#include "FinalPosTools.h"

#include "DataModelUtils/FinalPos/FinalPosTools.h"

#include "DentalGeometry/AutoIPR.h"
#include "DentalGeometry/IPContactsRedistribution.h"
#include "DentalGeometry/TeethContacts.h"
#include "DentalGeometry/TeethPositioning.h"

#include "DataModel/TeethIPRUtils.h"
#include "DataModel/TeethTransforms.h"

#include "MRViewer/MRAppendHistory.h"

namespace
{

void logOverlapLeft( const AutoIPR::MeasuredContact& contact )
{
    Logs::info(
        "Auto IPR: teeth {} and {} left overlapping: distance {:.3f} mm with {:.2f} mm planned",
        contact.toothPair.toothId.fdi(), contact.toothPair.nextToothId.fdi(), contact.distance, contact.plannedIPR );
}

// The contacts of the jaws the last redistribution left overlapping deeper than maxUncompensatedOverlap
int countOverlapsLeft(
    const std::vector<JawType>& jawTypes, const AutoIPR::Limits& limits,
    const std::optional<DentalBitset>& teethRegion )
{
    const auto jawPair = DataModel::getActiveJawPair();
    int overlapsLeft = 0;
    for ( const JawType jawType : jawTypes )
    {
        for ( const AutoIPR::MeasuredContact& contact : AutoIPR::measureFinalContacts( jawPair, jawType, teethRegion ) )
        {
            if ( contact.distance >= limits.maxUncompensatedOverlap )
                continue;
            logOverlapLeft( contact );
            ++overlapsLeft;
        }
    }
    return overlapsLeft;
}

void logShortContact( const AutoIPR::ShortContact& shortContact )
{
    const AutoIPR::MeasuredContact& contact = shortContact.contact;
    Logs::info(
        "Auto IPR: teeth {} and {} left short: distance {:.3f} mm with {:.2f} mm planned before, {:.2f} mm needed, "
        "{:.2f} mm added, {} left {:.2f} mm",
        contact.toothPair.toothId.fdi(), contact.toothPair.nextToothId.fdi(), contact.distance, contact.plannedIPR,
        shortContact.needed, shortContact.added, magic_enum::enum_name( shortContact.reason ), shortContact.roomLeft );
}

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

AutoIPRSummary autoIPR(
    const std::vector<JawType>& jawTypes, const AutoIPR::Limits& limits, const std::optional<DentalBitset>& teethRegion,
    const AutoIPR::Allocation allocation, const bool writeHistory )
{
    const auto jawPair = DataModel::getActiveJawPair();
    const float step = AutoIPR::iprStep();
    Logs::info(
        "Auto IPR limits: {:.2f}..{:.2f} mm per contact, {:.2f} mm per jaw, overlap left uncompensated down to {:.6f} mm, "
        "step {:.2f} mm, allocation {}",
        limits.minIprPerContact, limits.maxIprPerContact, limits.maxIprPerJaw, limits.maxUncompensatedOverlap, step,
        magic_enum::enum_name( allocation ) );

    std::vector<std::pair<JawType, AutoIPR::Proposal>> proposalByJaw;
    for ( const JawType jawType : jawTypes )
    {
        proposalByJaw.emplace_back(
            jawType,
            AutoIPR::propose(
                AutoIPR::measureFinalContacts( jawPair, jawType, teethRegion ),
                AutoIPR::plannedIPROnJaw( *jawPair, jawType ), limits, step, allocation ) );
    }

    AutoIPRSummary summary;
    for ( const auto& [jawType, proposal] : proposalByJaw )
    {
        summary.addedTotal += proposal.addedTotal;
        summary.contactCount += int( proposal.additions.size() );
        summary.shortOfNeedCount += int( proposal.shortContacts.size() );
        summary.shortContacts.insert(
            summary.shortContacts.end(), proposal.shortContacts.begin(), proposal.shortContacts.end() );
    }
    if ( writeHistory && summary.contactCount > 0 )
        MR::AppendHistory<SI::HistoryActions::IPRChanged>();

    for ( const auto& [jawType, proposal] : proposalByJaw )
    {
        for ( const AutoIPR::AddedIPR& addition : proposal.additions )
            Logs::info(
                "Auto IPR: {:.2f} mm added between teeth {} and {}", addition.value, addition.toothPair.toothId.fdi(),
                addition.toothPair.nextToothId.fdi() );
        for ( const AutoIPR::ShortContact& shortContact : proposal.shortContacts )
            logShortContact( shortContact );
        AutoIPR::apply( *jawPair, proposal );
        Logs::info(
            "Auto IPR on the {} jaw: {:.2f} mm over {} contacts, {} contacts left short of their need",
            toString( jawType ), proposal.addedTotal, proposal.additions.size(), proposal.shortContacts.size() );
    }
    return summary;
}

// One pass of Auto IPR, and a redistribution after it when it added anything
static AutoIPRSummary autoIPRAndRedistribute(
    User& plugin, const IPContactsRedistribution::DirectionType& directionType, const std::vector<JawType>& jawTypes,
    const AutoIPR::Limits& limits, const FinalPosToolsParams& params, const AutoIPR::Allocation allocation )
{
    const AutoIPRSummary passSummary = autoIPR( jawTypes, limits, params.teethRegion, allocation, params.writeHistory );
    Logs::info( "Auto IPR pass, {}: {:.2f} mm added", magic_enum::enum_name( allocation ), passSummary.addedTotal );
    if ( passSummary.contactCount > 0 )
    {
        for ( const JawType jawType : jawTypes )
            redistribute( directionType, jawType, plugin, DataModel::getActiveJawPair(), params );
    }
    return passSummary;
}

AutoIPRSummary autoIPRWithRedistribution(
    User& plugin, const IPContactsRedistribution::DirectionType& directionType, const std::vector<JawType>& jawTypes,
    const AutoIPR::Limits& limits, const FinalPosToolsParams& params )
{
    const int passCount =
        std::max( 1, MLHelpers::getConfig<int, "clinical.automationTools.autoIPR.redistributionIterations">() );
    const auto jawPair = DataModel::getActiveJawPair();
    for ( const JawType jawType : jawTypes )
        redistribute( directionType, jawType, plugin, jawPair, params );

    AutoIPRSummary summary;
    for ( int pass = 0; pass < passCount; ++pass )
    {
        const AutoIPRSummary passSummary = autoIPRAndRedistribute(
            plugin, directionType, jawTypes, limits, params, AutoIPR::Allocation::JawOverlapTotal );
        summary.addedTotal += passSummary.addedTotal;
        summary.contactCount += passSummary.contactCount;
        if ( passSummary.contactCount == 0 )
            break;
    }
    const AutoIPRSummary coveringSummary =
        autoIPRAndRedistribute( plugin, directionType, jawTypes, limits, params, AutoIPR::Allocation::PerContact );
    summary.addedTotal += coveringSummary.addedTotal;
    summary.contactCount += coveringSummary.contactCount;
    summary.shortContacts = coveringSummary.shortContacts;
    summary.shortOfNeedCount = countOverlapsLeft( jawTypes, limits, params.teethRegion );
    return summary;
}

float resetIPR( const std::vector<JawType>& jawTypes, const bool writeHistory )
{
    const auto jawPair = DataModel::getActiveJawPair();
    float removedTotal = 0.f;
    for ( const JawType jawType : jawTypes )
        removedTotal += AutoIPR::plannedIPROnJaw( *jawPair, jawType );
    if ( removedTotal <= 0.f )
    {
        Logs::info( "Reset IPR: the jaws carry no IPR" );
        return 0.f;
    }

    if ( writeHistory )
        MR::AppendHistory<SI::HistoryActions::IPRChanged>();
    for ( const JawType jawType : jawTypes )
    {
        const auto iprByPair = TeethIPRUtils::getIPRForJaw( *jawPair, jawType );
        Logs::info(
            "Reset IPR: {:.2f} mm removed from the {} jaw over {} contacts",
            AutoIPR::plannedIPROnJaw( *jawPair, jawType ), toString( jawType ), iprByPair.size() );
        for ( const auto& [toothPair, iprByStage] : iprByPair )
            TeethIPRUtils::removeAllTeethIPR( *jawPair, toothPair );
    }
    return removedTotal;
}

} // namespace FinalPosTools
