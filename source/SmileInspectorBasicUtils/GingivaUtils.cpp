#include "GingivaUtils.h"

DentalBitset collectTeethGingivaFollows(
    const Event& event, const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::ExactToothType toothType )
{
    DentalBitset changedTeeth;
    switch ( event.type() )
    {
    case Event::Type::TeethXfChanged:
    case Event::Type::PonticsXfChanged:
    case Event::Type::TeethMeshChanged:
    case Event::Type::TeethCrownChanged:
        if ( const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
            changedTeeth = eventData->toothIds;
        break;
    case Event::Type::StageChanged:
        if ( const auto eventData = reinterpret_cast<EventDataStageChanged*>( event.data() ) )
            changedTeeth = DataModel::getChangedPresentedStatusTeethIds(
                jawPair, DataModel::getActiveStageIndex(), *eventData, toothType );
        break;
    case Event::Type::TeethStatusChanged:
        if ( const auto eventData = reinterpret_cast<EventDataTeethStatusChanged*>( event.data() ) )
            changedTeeth =
                DataModel::getChangedPresentedStatusTeethIds( jawPair, DataModel::getActiveStageIndex(), *eventData );
        break;
    default:
        break;
    }
    return changedTeeth;
}
