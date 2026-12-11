#include "ToothChart.h"

#include "DataModelUtils.h"
#include "Tooth.h"

#include "Utils/JsonReflections.h"

#include <algorithm>

namespace DataModel
{

bool ToothChart::isToothStatusPresented(
    const ToothChartStatus status, const std::optional<StatusData>& data, const int stageIdx )
{
    if ( status == ToothChartStatus::NotExist )
        return false;

    if ( const auto extractedOnStage = getToothExtractionStage( status, data ) )
    {
        if ( stageIdx < extractedOnStage.value() )
            return true;
        return false;
    }
    return true;
}

std::optional<int> ToothChart::getToothExtractionStage(
    const ToothChartStatus status, const std::optional<StatusData>& data )
{
    if ( status == ToothChartStatus::Extracted )
    {
        if ( data && data->extractedOnStage >= 0 )
            return data->extractedOnStage;
        return 0;
    }
    return {};
}

ToothChart::ToothChart()
{}

ToothChartStatus ToothChart::getStatus( const ToothID id ) const
{
    auto status = statuses_.index()[id] ? statuses_[id] : ToothChartStatus::NotExist;
    //     Logs::trace(
    //         "ToothChart::getStatus ToothID {} ToothChartStatus {} ({})", id.fdi(),
    //         MLHelpers::JsonReflection::serializeObject( status ).toStyledString(), (int)( status ) );
    return status;
}

bool ToothChart::hasStatus( const ToothID id ) const
{
    return statuses_.index()[id];
}

int ToothChart::count( const ToothChartStatus status, const DentalBitset& teeth ) const
{
    return static_cast<int>( std::count_if(
        teeth.begin(), teeth.end(), [status, this]( auto id ) -> bool { return getStatus( id ) == status; } ) );
}

void ToothChart::setStatus( const ToothID id, const ToothChartStatus status, const std::optional<StatusData>& data )
{
    statuses_[id] = status;
    if ( data )
    {
        if ( !data_ )
            data_ = std::unordered_map<ToothID, StatusData>{};
        data_.value()[id] = *data;
    }
    else if ( data_ && data_->contains( id ) )
        data_->erase( id );
}

std::optional<ToothChart::StatusData> ToothChart::getStatusData( const ToothID id ) const
{
    if ( data_ && data_->contains( id ) )
        return data_->at( id );
    return {};
}

DentalBitset ToothChart::teethWithStatus( ToothChartStatus status, const DentalBitset& teeth ) const
{
    DentalBitset out;

    for ( const auto& tid : teeth )
    {
        if ( getStatus( tid ) == status )
            out.insert( tid );
    }
    return out;
}

} // namespace DataModel
