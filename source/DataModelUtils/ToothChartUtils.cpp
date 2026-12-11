#include "ToothChartUtils.h"

#include "DataModel/TeethIPRUtils.h"
#include "DataModel/ToothStagesUtils.h"

namespace
{

// False if tooth already has this status and data
bool sIsToothStatusChangeNeeded(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const ToothChartStatus statusNew,
    const std::optional<DataModel::ToothChart::StatusData>& data )
{
    if ( getToothStatus( jawPair, tid ) != statusNew )
        return true;
    const auto dataOld = getToothStatusData( jawPair, tid );
    if ( dataOld.has_value() != data.has_value() )
        return true;
    return dataOld.has_value() && dataOld.value() != data.value();
}

// Locked or extracted tooth loses its stages and IPRs
bool sIsToothStagesResetNeeded( const ToothChartStatus status )
{
    return status == ToothChartStatus::Locked || status == ToothChartStatus::Extracted;
}

} // namespace

namespace ToothChartUtils
{

void changeToothStatus(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const ToothChartStatus statusNew,
    const std::optional<DataModel::ToothChart::StatusData>& data,
    std::function<void( ToothID, ToothChartStatus, ToothChartStatus )> onStatusChangeCallback,
    const std::function<void( bool resetsStages )>& beforeChange )
{
    if ( !sIsToothStatusChangeNeeded( jawPair, tid, statusNew, data ) )
        return;

    const bool resetsStages = sIsToothStagesResetNeeded( statusNew );
    if ( beforeChange )
        beforeChange( resetsStages );

    const auto status = getToothStatus( jawPair, tid );
    Logs::info(
        "SetToothStatus: ToothID {}, ToothChartStatus {} ({})", tid.fdi(),
        MLHelpers::JsonReflection::serializeObject( statusNew ).toStyledString(), (int)( statusNew ) );

    if ( resetsStages )
    {
        DataModel::resetToothStages( jawPair, tid, true );
        TeethIPRUtils::removeIPRsForTooth( *jawPair, tid );
    }
    DataModel::setToothStatus( jawPair, tid, statusNew, data );
    if ( onStatusChangeCallback )
        onStatusChangeCallback( tid, statusNew, status );
}

void resetExtractedOnStageTeethStatus(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& teethIds )
{
    for ( const auto toothId : teethIds )
    {
        if ( const auto extractionStage = DataModel::getToothExtractionStage( jawPair, toothId ) )
        {
            if ( extractionStage.value() > 0 )
                DataModel::setToothStatus( jawPair, toothId, ToothChartStatus::Exist, {} );
        }
    }
}

DentalBitset teethExtractedPastStage( const std::shared_ptr<DataModel::JawPair>& jawPair, const int newFinalStageIdx )
{
    DentalBitset res;
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair ) )
    {
        if ( const auto extractionStage = DataModel::getToothExtractionStage( jawPair, tooth->getToothID() ) )
        {
            if ( extractionStage.value() > 0 && extractionStage.value() > newFinalStageIdx )
                res.insert( tooth->getToothID() );
        }
    }
    return res;
}

void correctExtractedOnStageTeethStatus(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int newFinalStageIdx )
{
    for ( const auto tid : teethExtractedPastStage( jawPair, newFinalStageIdx ) )
    {
        if ( newFinalStageIdx > 0 )
        {
            DataModel::ToothChart::StatusData data;
            data.extractedOnStage = newFinalStageIdx;
            DataModel::setToothStatus( jawPair, tid, ToothChartStatus::Extracted, data );
        }
        else
        {
            DataModel::setToothStatus( jawPair, tid, ToothChartStatus::Exist, {} );
        }
    }
}

} // namespace ToothChartUtils
