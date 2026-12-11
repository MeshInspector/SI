#include "DentalObject.h"

#include "Case.h"
#include "DataModelUtils.h"

#include "Utils/Logs.h"

#include <json/value.h>

namespace DataModel
{

DentalObject::DentalObject()
{
    setParentLocked( true );
}

void DentalObject::setXf( const MR::AffineXf3f& xf, MR::ViewportId id )
{
    if ( DataModel::isCaseLocked() )
    {
        Logs::error( "Case is locked, function setXf()" );
        return;
    }

    xfChanging_ = true;
    MR::Object::setXf( xf, id );
    xfChanging_ = false;
}

void DentalObject::resetXf( MR::ViewportId id )
{
    if ( DataModel::isCaseLocked() )
    {
        Logs::error( "Case is locked, function resetXf()" );
        return;
    }

    xfChanging_ = true;
    MR::Object::resetXf( id );
    xfChanging_ = false;
}

void DentalObject::serializeFields_( Json::Value& root ) const
{
    const auto& validationResult = validateDataForSerialize_();
    if ( validationResult.size() )
    {
        // It is critical DataModel error. A reason needs to be fixed, specially in case of occur during save
        // (non-load). For load, case will be fixed during resave.
        Logs::error(
            "Datamodel data validation failed for object name:{} type: {} ", name_, MLHelpers::typeName( *this ) );
        assert( false );
    }

    if ( SerializationGuard::serializeMRmetadataEnabled() )
        MR::Object::serializeFields_( root );

    root["Name"] = name_;
    root["Type"].append( typeName() );
}

void DentalObject::deserializeFields_( const Json::Value& root )
{
    //    MR::Object::deserializeFields_(root);
    deserializeFieldsDental_( root );
    applyValidationFixes( validateDataForSerialize_() );
}

GeometryDataUpdater::ValidationResult DentalObject::validateDataForSerialize_() const
{
    return {};
}

void DentalObject::deserializeFieldsDental_( const Json::Value& root )
{
    name_ = root["Name"].asString();
}

} // namespace DataModel
