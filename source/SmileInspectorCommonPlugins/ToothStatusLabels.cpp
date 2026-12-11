#include "ToothStatusLabels.h"

#include "DataModelUtils/i18n.h"

namespace ToothStatusLabels
{

std::string name( const ToothChartStatus status, const std::optional<int> extractionStage )
{
    switch ( status )
    {
    case ToothChartStatus::Exist:
        return s_tr( "Exist" );
    case ToothChartStatus::NotExist:
        return s_tr( "Not Exist" );
    case ToothChartStatus::Extracted:
        if ( extractionStage && extractionStage.value() > 0 )
            return fmt::format( f_tr( "Extracted on {}" ), extractionStage.value() );
        return s_tr( "Extracted" );
    case ToothChartStatus::Locked:
        return s_tr( "Locked" );
    case ToothChartStatus::LockedFinPos:
        return s_tr( "Locked in FinPos" );
    }
    return "Unknown";
}

} // namespace ToothStatusLabels
