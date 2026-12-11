#pragma once
#include "exports.h"

#include "JawPair.h"
#include "TeethIPR.h"
#include "ToothPairId.h"

namespace TeethIPRUtils
{

// get IPR value from specified stage. In case if stage has no IPR applied returns nullopt
DATAMODEL_API std::optional<DataModel::TeethIPR> getIPRForStage(
    const DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId, int stageNumber );

// get IPR value from the first stage where it was applied
DATAMODEL_API std::optional<DataModel::TeethIPR> getFirstIPRValue(
    const DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId );

// get IPRs only for teeth of the jaw
DATAMODEL_API const std::map<DataModel::ToothPairId, std::map<int, float>> getIPRForJaw(
    const DataModel::JawPair& jawPair, JawType jawType );

// set IPR to specified stage
DATAMODEL_API void setTeethIPR(
    const float iprValue, DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId, int stageNumber = 0 );

// if specified stage has IPR, adds to it, otherwise just sets specified IPR value to it
// IPR value cannot become more than maxIprValue
DATAMODEL_API void addTeethIPR(
    const float iprValue, const float maxIprValue, DataModel::JawPair& jawPair,
    const DataModel::ToothPairId& toothPairId, int stageNumber );

// remove IPR from specified stage
DATAMODEL_API void removeTeethIPR(
    DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId, int stageNumber );

// remove IPR from all stages
DATAMODEL_API void removeAllTeethIPR( DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId );

// sum all IPRs on different stages and assign the total value to the first stage
DATAMODEL_API void mergeTeethIPR(
    DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId, const float maxIprValue );

// what a strategy does to the planned IPR of the jaw it rebuilds; set by `clinical.Staging.iprOnStrategyApply`
enum class IPROnStrategyApply
{
    MoveToPlanStart, // one value per stage from stage 0, keeping their order and values
    MergeOnFirstStage, // their sum on stage 0
    Remove, // no IPR left on the jaw
};

// rearranges the planned IPR of the jaw for a freshly built plan, as `clinical.Staging.iprOnStrategyApply` says
DATAMODEL_API void rearrangeIPRForNewPlan( DataModel::JawPair& jawPair, const JawType jawType );

// same, with the mode given explicitly
DATAMODEL_API void rearrangeIPRForNewPlan(
    DataModel::JawPair& jawPair, const JawType jawType, const IPROnStrategyApply mode );

// move all IPRs after startStage by shift value. Shift can be negative.
DATAMODEL_API void shiftTeethIPR(
    DataModel::JawPair& jawPair, const JawType jawType, const int startStage, const int shift,
    const bool notShiftOnEqualStage = false );

DATAMODEL_API void removeIPRsForTooth( DataModel::JawPair& jawPair, const ToothID& tid );

// Holds back IPR_Changed while it lives: its subscribers redraw the scene, which a worker thread rewriting IPR may not.
class ScopedIPRSignalBlock
{
public:
    DATAMODEL_API ScopedIPRSignalBlock();
    DATAMODEL_API ~ScopedIPRSignalBlock();
    ScopedIPRSignalBlock( const ScopedIPRSignalBlock& ) = delete;
    ScopedIPRSignalBlock& operator=( const ScopedIPRSignalBlock& ) = delete;
};

// True while a ScopedIPRSignalBlock is alive.
DATAMODEL_API bool isIPRSignalBlocked();

} // namespace TeethIPRUtils
