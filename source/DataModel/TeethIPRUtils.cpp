#include "TeethIPRUtils.h"

#include "Event.h"

#include "Settings/global_config.h"

#include <algorithm>
#include <atomic>
#include <map>

namespace TeethIPRUtils
{

std::optional<DataModel::TeethIPR> getIPRForStage(
    const DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId, int stageNumber )
{
    const auto& iprData = jawPair.getIPR();
    if ( iprData.contains( toothPairId ) )
    {
        const std::map<int, float>& iprByStage = iprData.at( toothPairId );
        if ( iprByStage.contains( stageNumber ) )
        {
            DataModel::TeethIPR teethIPR;
            teethIPR.iprValue = iprByStage.at( stageNumber );
            teethIPR.toothPair = toothPairId;
            teethIPR.stageNumber = stageNumber;
            return teethIPR;
        }
    }

    return std::nullopt;
}

std::optional<DataModel::TeethIPR> getFirstIPRValue(
    const DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId )
{
    const auto& iprData = jawPair.getIPR();
    if ( iprData.contains( toothPairId ) )
    {
        const std::map<int, float>& iprByStage = iprData.at( toothPairId );
        if ( !iprByStage.empty() )
        {
            DataModel::TeethIPR teethIPR;
            teethIPR.iprValue = iprByStage.begin()->second;
            teethIPR.toothPair = toothPairId;
            teethIPR.stageNumber = iprByStage.begin()->first;
            return teethIPR;
        }
    }

    return std::nullopt;
}

const std::map<DataModel::ToothPairId, std::map<int, float>> getIPRForJaw(
    const DataModel::JawPair& jawPair, JawType jawType )
{
    std::map<DataModel::ToothPairId, std::map<int, float>> iprForJaw;

    const auto& iprData = jawPair.getIPR();

    for ( const auto& [toothPairId, value] : iprData )
    {
        if ( toothPairId.toothId.jawType() == jawType && toothPairId.nextToothId.jawType() == jawType )
        {
            iprForJaw.emplace( toothPairId, value );
        }
    }

    return iprForJaw;
}

namespace
{
std::atomic<int> gIPRSignalBlocks{ 0 };
}

ScopedIPRSignalBlock::ScopedIPRSignalBlock()
{
    ++gIPRSignalBlocks;
}

ScopedIPRSignalBlock::~ScopedIPRSignalBlock()
{
    --gIPRSignalBlocks;
}

bool isIPRSignalBlocked()
{
    return gIPRSignalBlocks.load() > 0;
}

void sendSignalChangedIPR( const DataModel::ToothPairId& toothPairId )
{
    if ( isIPRSignalBlocked() )
    {
        return;
    }

    DentalBitset changedIds;
    changedIds.set( toothPairId.toothId, true );
    changedIds.set( toothPairId.nextToothId, true );
    EventDataTeethChanged eventData{ changedIds };
    DataModel::signal()( { Event::Type::IPR_Changed, &eventData } );
}

void setTeethIPR(
    const float iprValue, DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId,
    int stageNumber /* = 0 */ )
{
    jawPair.getIPRref()[toothPairId][stageNumber] = iprValue;
    sendSignalChangedIPR( toothPairId );
}

void addTeethIPR(
    const float iprValue, const float maxIprValue, DataModel::JawPair& jawPair,
    const DataModel::ToothPairId& toothPairId, int stageNumber )
{
    float totalValue = iprValue;

    const auto mayBeIPR = TeethIPRUtils::getIPRForStage( jawPair, toothPairId, stageNumber );
    if ( mayBeIPR.has_value() )
    {
        totalValue += mayBeIPR.value().iprValue;
        totalValue = std::min( totalValue, maxIprValue );
    }

    setTeethIPR( totalValue, jawPair, toothPairId, stageNumber );
}

void removeTeethIPR( DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId, int stageNumber )
{
    auto& iprData = jawPair.getIPRref();
    if ( iprData.contains( toothPairId ) )
    {
        std::map<int, float>& iprByStage = iprData.at( toothPairId );
        iprByStage.erase( stageNumber );
        sendSignalChangedIPR( toothPairId );
    }
}

void removeAllTeethIPR( DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId )
{
    auto& iprData = jawPair.getIPRref();
    if ( iprData.contains( toothPairId ) )
    {
        iprData.erase( toothPairId );
        sendSignalChangedIPR( toothPairId );
    }
}

void mergeTeethIPR( DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId, const float maxIprValue )
{
    auto& iprData = jawPair.getIPRref();
    if ( iprData.contains( toothPairId ) )
    {
        std::map<int, float>& iprByStage = iprData.at( toothPairId );

        float totalIPR = 0.f;
        for ( const auto& [_, iprValue] : iprByStage )
        {
            totalIPR += iprValue;
        }

        totalIPR = std::min( totalIPR, maxIprValue );

        iprByStage.clear();
        iprByStage[0] = totalIPR;

        sendSignalChangedIPR( toothPairId );
    }
}

namespace
{

bool sIsPairOfJaw( const DataModel::ToothPairId& toothPairId, const JawType jawType )
{
    return toothPairId.toothId.jawType() == jawType && toothPairId.nextToothId.jawType() == jawType;
}

void sMoveIPRToPlanStart( DataModel::JawPair& jawPair, const JawType jawType, DentalBitset& changedIds )
{
    for ( auto& [toothPairId, iprByStage] : jawPair.getIPRref() )
    {
        if ( !sIsPairOfJaw( toothPairId, jawType ) || iprByStage.empty() )
        {
            continue;
        }

        std::map<int, float> movedIprByStage;
        int movedStage = 0;
        for ( const auto& [_, iprValue] : iprByStage )
        {
            movedIprByStage[movedStage++] = iprValue;
        }

        if ( movedIprByStage != iprByStage )
        {
            iprByStage = std::move( movedIprByStage );

            changedIds.set( toothPairId.toothId, true );
            changedIds.set( toothPairId.nextToothId, true );
        }
    }
}

void sMergeIPROnFirstStage( DataModel::JawPair& jawPair, const JawType jawType, DentalBitset& changedIds )
{
    for ( auto& [toothPairId, iprByStage] : jawPair.getIPRref() )
    {
        if ( !sIsPairOfJaw( toothPairId, jawType ) || iprByStage.empty() )
        {
            continue;
        }

        float totalIPR = 0.f;
        for ( const auto& [_, iprValue] : iprByStage )
        {
            totalIPR += iprValue;
        }

        const std::map<int, float> mergedIprByStage{ { 0, totalIPR } };
        if ( mergedIprByStage != iprByStage )
        {
            iprByStage = mergedIprByStage;

            changedIds.set( toothPairId.toothId, true );
            changedIds.set( toothPairId.nextToothId, true );
        }
    }
}

void sRemoveIPROfJaw( DataModel::JawPair& jawPair, const JawType jawType, DentalBitset& changedIds )
{
    std::erase_if(
        jawPair.getIPRref(),
        [jawType, &changedIds]( const auto& kv )
        {
            if ( !sIsPairOfJaw( kv.first, jawType ) )
            {
                return false;
            }

            if ( !kv.second.empty() )
            {
                changedIds.set( kv.first.toothId, true );
                changedIds.set( kv.first.nextToothId, true );
            }
            return true;
        } );
}

} // namespace

void rearrangeIPRForNewPlan( DataModel::JawPair& jawPair, const JawType jawType )
{
    rearrangeIPRForNewPlan(
        jawPair, jawType, MLHelpers::getConfig<IPROnStrategyApply, "clinical.Staging.iprOnStrategyApply">() );
}

void rearrangeIPRForNewPlan( DataModel::JawPair& jawPair, const JawType jawType, const IPROnStrategyApply mode )
{
    DentalBitset changedIds;

    switch ( mode )
    {
    case IPROnStrategyApply::MoveToPlanStart:
        sMoveIPRToPlanStart( jawPair, jawType, changedIds );
        break;
    case IPROnStrategyApply::MergeOnFirstStage:
        sMergeIPROnFirstStage( jawPair, jawType, changedIds );
        break;
    case IPROnStrategyApply::Remove:
        sRemoveIPROfJaw( jawPair, jawType, changedIds );
        break;
    }

    if ( !changedIds.empty() && !isIPRSignalBlocked() )
    {
        EventDataTeethChanged eventData{ changedIds };
        DataModel::signal()( { Event::Type::IPR_Changed, &eventData } );
    }
}

void shiftTeethIPR(
    DataModel::JawPair& jawPair, const JawType jawType, const int startStage, const int shift,
    const bool notShiftOnEqualStage )
{
    auto& iprData = jawPair.getIPRref();
    DentalBitset changedIds;

    for ( auto& [toothPairId, iprByStage] : iprData )
    {
        if ( toothPairId.toothId.jawType() != jawType || toothPairId.nextToothId.jawType() != jawType )
        {
            continue;
        }

        std::map<int, float> iprChanged;
        bool changed = false;
        for ( auto& [stage, iprValue] : iprByStage )
        {
            const int newStage = stage + shift;

            if ( newStage >= 0 )
            {
                if ( notShiftOnEqualStage ? stage > startStage : stage >= startStage )
                {
                    iprChanged[newStage] = iprValue;
                    changed = true;
                }
                else if ( stage < startStage + shift ) // check needed in case of negative shift
                {
                    iprChanged[stage] = iprValue;
                    changed = true;
                }
            }
        }

        if ( changed )
        {
            iprByStage = std::move( iprChanged );

            changedIds.set( toothPairId.toothId, true );
            changedIds.set( toothPairId.nextToothId, true );
        }
    }

    if ( !changedIds.empty() && !isIPRSignalBlocked() )
    {
        EventDataTeethChanged eventData{ changedIds };
        DataModel::signal()( { Event::Type::IPR_Changed, &eventData } );
    }
}

void removeIPRsForTooth( DataModel::JawPair& jawPair, const ToothID& tid )
{
    DentalBitset changedIds;
    std::erase_if(
        jawPair.getIPRref(),
        [tid, &changedIds]( const auto& kv )
        {
            const auto& toothPairId = kv.first;
            if ( toothPairId.toothId == tid || toothPairId.nextToothId == tid )
            {
                changedIds.set( toothPairId.toothId, true );
                changedIds.set( toothPairId.nextToothId, true );
                return true;
            }
            return false;
        } );

    if ( !changedIds.empty() && !isIPRSignalBlocked() )
    {
        EventDataTeethChanged eventData{ changedIds };
        DataModel::signal()( { Event::Type::IPR_Changed, &eventData } );
    }
}

} // namespace TeethIPRUtils
