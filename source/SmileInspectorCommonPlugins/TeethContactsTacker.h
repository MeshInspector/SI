#pragma once
#include "exports.h"

#include "DataModel/DentalContainer.h"
#include "DataModel/DentalContainerThreadSafe.h"
#include "DataModel/JawPair.h"

#include "Geometry/ArchFormApproximation.h"

#include "MRMesh/MRMeshDistance.h"

namespace DataModel
{
struct TeethContact;
}

namespace TeethContacts
{

// Geometry class (but plugin-like) for fast computation of teeth contacts values,
// connected to signals (i.e. is tracking teeth movements and theirs mesh changes).
// Should be the only place where contacts are computed and stored. Is a back-end for IPLables plugin.
class COREPLUGINS_CLASS CachedContactsCalculator
{
public:
    // Request singletone class instance to access its data about computed contacts
    COREPLUGINS_API static CachedContactsCalculator& instanceRef();

    // Compute contact if is not calculated and return computed contact
    COREPLUGINS_API const std::shared_ptr<DataModel::TeethContact>& getContact(
        const ToothID id, const DentalBitset& teethIds, const bool force = false );

    COREPLUGINS_API DentalBitset
    resetContacts( const DentalBitset& contactsForUpdate, const DentalBitset& presentedTeeth );

    // Connect to signals (teeth movements and theirs meshes changes), should happen on case opening and teeth
    // creation (at least)
    COREPLUGINS_API void start();
    // Disconnect from signals
    COREPLUGINS_API void stop();

    DataModel::ExactToothType getToothType() const { return toothType_; }
    void setToothType( const DataModel::ExactToothType toothType );
private:
    CachedContactsCalculator();

    std::shared_ptr<DataModel::JawPair> jawPair_;
    DentalContainer<std::shared_ptr<DataModel::TeethContact>> contacts_;

    std::mutex mutex_;

    // set when start
    DataModel::ExactToothType toothType_ = DataModel::ExactToothType::Tooth;

    boost::signals2::scoped_connection dataConnection_;
};

} // namespace TeethContacts
