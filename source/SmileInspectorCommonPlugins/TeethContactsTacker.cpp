#include "TeethContactsTacker.h"

#include "DentalGeometry/TeethContacts.h"

#include "DataModel/DataModelUtils.h"
#include "DataModel/TeethContact.h"

#include "MRMesh/MRBox.h"
#include "MRMesh/MRIntersection.h"
#include "MRMesh/MRMeshMeshDistance.h"
#include "MRMesh/MRObjectsAccess.h"

#include <tbb/parallel_for.h>
#include <tbb/parallel_for_each.h>

namespace
{

// the teeth and pontics of the given type an object brings into the scene or takes out of it, with its subtree
DentalBitset sToothIdsOfTree( const std::shared_ptr<MR::Object>& root, const DataModel::ExactToothType toothType )
{
    DentalBitset ids;
    if ( !root )
        return ids;
    const auto insert = [&ids, toothType]( const DataModel::Tooth& tooth )
    {
        if ( tooth.getToothID().isPontic() ? DataModel::needPontics( toothType ) : DataModel::needTeeth( toothType ) )
            ids.insert( tooth.getToothID() );
    };
    for ( const auto& tooth : MR::getAllObjectsInTree<DataModel::Tooth>( root.get(), MR::ObjectSelectivityType::Any ) )
        insert( *tooth );
    if ( const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( root ) )
        insert( *tooth );
    return ids;
}

} // namespace

namespace TeethContacts
{

CachedContactsCalculator::CachedContactsCalculator()
{}

CachedContactsCalculator& CachedContactsCalculator::instanceRef()
{
    static CachedContactsCalculator value;
    return value;
}

void CachedContactsCalculator::start()
{
    stop();

    jawPair_ = DataModel::getActiveJawPair();

    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            const int currentStageIndex = DataModel::getActiveStageIndex();

            EventDataTeethContactChanged eventDataTeethContactChanged;
            DentalBitset changedIds;
            if ( event.type() == Event::Type::TeethXfChanged || event.type() == Event::Type::TeethMeshChanged ||
                 event.type() == Event::Type::TeethCrownChanged || event.type() == Event::Type::IPR_Changed )
            {
                if ( const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
                {
                    changedIds = eventData->toothIds;
                    if ( event.type() == Event::Type::TeethXfChanged )
                        eventDataTeethContactChanged.changedType = EventDataTeethContactChanged::ChangedType::Xf;
                    else if (
                        event.type() == Event::Type::TeethMeshChanged ||
                        event.type() == Event::Type::TeethCrownChanged )
                        eventDataTeethContactChanged.changedType = EventDataTeethContactChanged::ChangedType::Mesh;
                    else
                        eventDataTeethContactChanged.changedType = EventDataTeethContactChanged::ChangedType::IPR;
                }
            }
            else if ( event.type() == Event::Type::StageChanged || event.type() == Event::Type::TeethStatusChanged )
            {
                // collect added or removed teeth
                if ( event.type() == Event::Type::StageChanged )
                {
                    if ( const auto data = reinterpret_cast<EventDataStageChanged*>( event.data() ) )
                        changedIds = DataModel::getChangedPresentedStatusTeethIds(
                            jawPair_, currentStageIndex, *data, toothType_ );
                }
                else if ( const auto data = reinterpret_cast<EventDataTeethStatusChanged*>( event.data() ) )
                {
                    // collect changed teeth ids
                    changedIds = DataModel::getChangedPresentedStatusTeethIds( jawPair_, currentStageIndex, *data );
                }
                eventDataTeethContactChanged.changedType = EventDataTeethContactChanged::ChangedType::Mesh;
            }
            else if ( event.type() == Event::Type::ObjectAdded )
            {
                // teeth added to another revision, as merging a setup does, are not of this cache
                const auto data = reinterpret_cast<EventDataObjectAdded*>( event.data() );
                if ( data && data->object && jawPair_ && data->object->isAncestor( jawPair_.get() ) )
                    changedIds = sToothIdsOfTree( data->object, toothType_ );
                eventDataTeethContactChanged.changedType = EventDataTeethContactChanged::ChangedType::Mesh;
            }
            else if ( event.type() == Event::Type::ObjectRemoved )
            {
                if ( const auto data = reinterpret_cast<EventDataObjectRemoved*>( event.data() ) )
                    changedIds = sToothIdsOfTree( data->object, toothType_ );
                eventDataTeethContactChanged.changedType = EventDataTeethContactChanged::ChangedType::Mesh;
            }

            eventDataTeethContactChanged.toothIds = resetContacts(
                changedIds,
                DataModel::getTeethIdsPresented( jawPair_, currentStageIndex, JawType::Unknown, toothType_ ) );
            if ( !eventDataTeethContactChanged.toothIds.empty() )
            {
                // a removed tooth has already left the scene: only its neighbours are left to update
                eventDataTeethContactChanged.toothIds = eventDataTeethContactChanged.toothIds &
                    DataModel::getTeethIds( jawPair_, JawType::Unknown, DataModel::ExactToothType::Any );
            }

            if ( !eventDataTeethContactChanged.toothIds.empty() )
            {
                DataModel::signal()( { Event::Type::TeethIPContactsChanged, &eventDataTeethContactChanged } );
            }
        } );
}

void CachedContactsCalculator::stop()
{
    dataConnection_.disconnect();
    contacts_.clear();
}

const std::shared_ptr<DataModel::TeethContact>& CachedContactsCalculator::getContact(
    const ToothID tid, const DentalBitset& teethIds, const bool force )
{
    std::unique_lock lock( mutex_ );

    if ( !tid.isValid() )
    {
        MLHelpers::fatalError( fmt::format( "Invalid tooth id" ) );
    }

    static std::shared_ptr<DataModel::TeethContact> invalidContact;

    if ( !teethIds[tid] )
        return invalidContact;

    const auto toothNextId = DataModel::getNextToothId( tid, teethIds );
    if ( !toothNextId.isValid() || tid.jawType() != toothNextId.jawType() )
        return invalidContact;

    const auto tooth = DataModel::getTooth( jawPair_, tid );
    const auto nextTooth = DataModel::getTooth( jawPair_, toothNextId );
    // a contact with a neighbour that has since gone, or with the one an added tooth now stands before, is stale
    if ( force || !contacts_[tid] || contacts_[tid]->toothPair.nextToothId != toothNextId )
    {
        const auto measureContact = ContactMeasurer::onStage( *jawPair_, DataModel::getActiveStageIndex() );
        contacts_[tid] = measureContact( tooth, nextTooth, tooth->xf(), nextTooth->xf() );
    }
    return contacts_[tid];
}

DentalBitset CachedContactsCalculator::resetContacts(
    const DentalBitset& contactsForUpdate, const DentalBitset& presentedTeeth )
{
    std::unique_lock lock( mutex_ );

    DentalBitset reseted;

    const DentalBitset currentRange = DataModel::getTeethIds( jawPair_, JawType::Unknown, toothType_ );

    // collect changed teeth ids
    for ( auto tid : contactsForUpdate )
    {
        // reset contact
        {
            contacts_[tid] = {}; // reset contact
            reseted.insert( tid );
        }

        // reset previous presented contact if exists
        {
            const auto prevId = DataModel::getPrevToothId( tid, presentedTeeth );
            if ( prevId.isValid() )
            {
                contacts_[prevId] = {};
                reseted.insert( prevId );
            }
        }

        // find all contacts with tid
        for ( const auto it : currentRange )
        {
            const auto& contact = contacts_[it];
            if ( !contact )
                continue;

            if ( contact->toothPair.toothId == tid || contact->toothPair.nextToothId == tid )
            {
                contacts_[it] = {};
                reseted.insert( it );
            }
        }
    }
    return reseted;
}

void CachedContactsCalculator::setToothType( const DataModel::ExactToothType toothType )
{
    EventDataTeethContactChanged eventDataTeethContactChanged;
    {
        std::unique_lock lock( mutex_ );

        toothType_ = toothType;
        contacts_.clear();

        eventDataTeethContactChanged.changedType = EventDataTeethContactChanged::ChangedType::Mesh;
        eventDataTeethContactChanged.toothIds = DataModel::getTeethIds( jawPair_, JawType::Unknown, toothType_ );
    }

    if ( !eventDataTeethContactChanged.toothIds.empty() )
    {
        DataModel::signal()( { Event::Type::TeethIPContactsChanged, &eventDataTeethContactChanged } );
    }
}

} // namespace TeethContacts
