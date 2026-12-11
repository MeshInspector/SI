#include "Veneer.h"

#include "Event.h"
#include "Jaw.h"

#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Veneer )

Veneer::Veneer()
{}

std::shared_ptr<MR::Object> Veneer::clone() const
{
    auto res = std::make_shared<Veneer>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> Veneer::shallowClone() const
{
    auto res = std::make_shared<Veneer>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

const JawType Veneer::getJawType() const
{
    if ( const auto jaw = dynamic_cast<const Jaw*>( parent() ) )
    {
        return jaw->getJawType();
    }
    return JawType::Unknown;
}

void Veneer::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Veneer>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void Veneer::onGeometryChanged( const std::shared_ptr<DentalMeshObject::DentalDataWithMesh>& backup )
{
    if ( backup )
    {
        // we want to protect from corruption dental data while mesh changing and we restore dental data before
        // geometry changed (this code may be removed later after all the problems with unauthorized data modification
        // are resolved.)
        sculptingProtectedDentalMesh_.protectedRegion =
            backup->dentalData->sculptingProtectedDentalMesh.protectedRegion;

        if ( sculptingProtectedDentalMesh_.protectedRegion.any() && backup->meshBeforeChanges &&
             *backup->meshBeforeChanges != *meshPtr() )
        {
            GeometryDataUpdater::GeometryUpdaterData geometryUpdaterData{ *backup->meshBeforeChanges, *meshPtr() };
            MR::FaceBitSet region = backup->dentalData->sculptingProtectedDentalMesh.protectedRegion;
            GeometryDataUpdater::updateCheckNormals( geometryUpdaterData, region );
            setProtectedRegion( region ); // update and send DentalProtectedAreaChanged event
        }
    }

    // all dental data synchronized with mesh
    setDirtyGeometry( false );

    // send signal
    EventDataDentalGeometryChanged eventData{ this };
    DataModel::signal()( { Event::Type::DentalGeometryChanged, &eventData } );
}

} // namespace DataModel
