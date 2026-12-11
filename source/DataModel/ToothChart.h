#pragma once
#include "exports.h"

#include "DentalBitset.h"
#include "DentalContainer.h"
#include "ToothId.h"

#include "Utils/JsonReflections.h"

#include <string>
#include <unordered_map>
#include <vector>

enum class ToothChartStatus
{
    Exist,
    NotExist,
    Extracted,
    Locked,
    LockedFinPos
};

namespace DataModel
{

class ToothChart
{
public:
    struct StatusData
    {
        int extractedOnStage = -1; // stage where tooth was extracted
        bool operator==( const StatusData& ) const = default;

        MLHELPERS_REFLECTED(("ExtractedOnStage", extractedOnStage))
    };
    DATAMODEL_API static bool isToothStatusPresented(
        const ToothChartStatus status, const std::optional<StatusData>& data = {}, const int stageIdx = INT_MAX );
    DATAMODEL_API static std::optional<int> getToothExtractionStage(
        const ToothChartStatus status, const std::optional<StatusData>& data );

    DATAMODEL_API int count(
        const ToothChartStatus status, const DentalBitset& teeth = DentalBitset::Presets::allTeeth() ) const;

    DATAMODEL_API ToothChart();
    DATAMODEL_API ToothChart( const ToothChart& toothChart ) = default;

    DATAMODEL_API ToothChartStatus getStatus( const ToothID id ) const;
    DATAMODEL_API bool hasStatus( const ToothID id ) const;
    DATAMODEL_API void setStatus(
        const ToothID id, const ToothChartStatus status, const std::optional<StatusData>& data = {} );
    DATAMODEL_API std::optional<StatusData> getStatusData( const ToothID id ) const;

    DATAMODEL_API DentalBitset
    teethWithStatus( ToothChartStatus status, const DentalBitset& teeth = DentalBitset::Presets::allTeeth() ) const;

    const DentalBitset& statusIndex() const { return statuses_.index(); }
private:
    DentalContainer<ToothChartStatus> statuses_;
    std::optional<std::unordered_map<ToothID, StatusData>> data_;
public:
    MLHELPERS_REFLECTED(("Statuses", statuses_)("Data", data_))
};

} // namespace DataModel
