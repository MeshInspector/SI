#include "CTTooth.h"

#include "DataModelUtils.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{
static const char ACCEPTED_FLAG[] = "AcceptedFlag";
static const char ORIGIN[] = "Origin";

MR_ADD_CLASS_FACTORY( CTTooth )

CTTooth::CTTooth() : DentalMeshObject()
{}

CTTooth::CTTooth( const CTTooth& other ) : DentalMeshObject( other )
{
    toothID_ = other.toothID_;
    accepted_ = other.accepted_;
    origin_ = other.origin_;
}

std::shared_ptr<MR::Object> CTTooth::clone() const
{
    auto res = std::make_shared<CTTooth>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> CTTooth::shallowClone() const
{
    auto res = std::make_shared<CTTooth>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

const ToothID CTTooth::getToothID() const
{
    return toothID_;
}

void CTTooth::setToothID( const ToothID toothID )
{
    assert( toothID.isValid() );
    toothID_ = toothID;

    setName( std::string( TypeName() ) + "_" + std::to_string( toothID.fdi() ) );
}

bool CTTooth::isAccepted() const
{
    return accepted_;
}

void CTTooth::setAccepted( bool accepted )
{
    accepted_ = accepted;
}

CTToothOrigin CTTooth::getOrigin() const
{
    return origin_;
}

void CTTooth::setOrigin( CTToothOrigin origin )
{
    origin_ = origin;
}

void CTTooth::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<CTTooth>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void CTTooth::serializeFields_( Json::Value& root ) const
{
    DentalMeshObject::serializeFields_( root );

    root["ToothID"] = MLHelpers::JsonReflection::serializeObject( toothID_ );
    root[ACCEPTED_FLAG] = accepted_;
    root[ORIGIN] = MLHelpers::JsonReflection::serializeObject( origin_ );
}

void CTTooth::deserializeFieldsDental_( const Json::Value& root )
{
    DentalMeshObject::deserializeFieldsDental_( root );

    MLHelpers::JsonReflection::deserializeObject( toothID_, root["ToothID"] );

    if ( root.isMember( ACCEPTED_FLAG ) && root[ACCEPTED_FLAG].isBool() )
    {
        accepted_ = root[ACCEPTED_FLAG].asBool();
    }
    else
    {
        // compatibility: mark all previously created teeth as accepted
        accepted_ = true;
    }

    MLHelpers::JsonReflection::deserializeObject( origin_, root[ORIGIN] );
}

} // namespace DataModel
