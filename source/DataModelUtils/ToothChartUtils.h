#pragma once
#include "exports.h"

#include "DataModel/JawPair.h"
#include "DataModel/ToothChart.h"

#include <functional>
#include <memory>
#include <optional>

namespace ToothChartUtils
{

// Applies status; locked or extracted tooth also loses its stages and IPRs (resetsStages). Nothing if status and
// data are same; otherwise beforeChange runs before anything changes, e.g. to record history
DATAMODELUTILS_API void changeToothStatus(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const ToothChartStatus statusNew,
    const std::optional<DataModel::ToothChart::StatusData>& data,
    std::function<void( ToothID, ToothChartStatus, ToothChartStatus )> onStatusChangeCallback = {},
    const std::function<void( bool resetsStages )>& beforeChange = {} );

// Given teeth extracted on a stage past initial exist again: their stages were reset, so that stage is gone
DATAMODELUTILS_API void resetExtractedOnStageTeethStatus(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& teethIds );

// Teeth extracted on stage past newFinalStageIdx, ones correctExtractedOnStageTeethStatus changes
DATAMODELUTILS_API DentalBitset
teethExtractedPastStage( const std::shared_ptr<DataModel::JawPair>& jawPair, const int newFinalStageIdx );

// Such teeth get extracted on newFinalStageIdx, or exist again if it is initial; no history
DATAMODELUTILS_API void correctExtractedOnStageTeethStatus(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int newFinalStageIdx );

} // namespace ToothChartUtils
