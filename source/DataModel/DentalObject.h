#pragma once

#include "exports.h"

#include "Geometry/GeometryDataUpdater.h"

#include "MRMesh/MRObject.h"

namespace DataModel
{

class DentalObject : public MR::Object
{
public:
    virtual const char* typeName() const override = 0;

    DATAMODEL_API std::shared_ptr<MR::Object> clone() const override = 0;

    DATAMODEL_API void setXf( const MR::AffineXf3f& xf, MR::ViewportId id = {} ) override;
    DATAMODEL_API void resetXf( MR::ViewportId id = {} ) override;

    DATAMODEL_API bool isXfChanging() const { return xfChanging_; }

    // TODO: move inside MR::Object
    template <typename T>
    std::shared_ptr<T> findExactChild()
    {
        for ( const auto& child : children_ )
        {
            auto* p = child.get();
            if ( p && typeid( *p ) == typeid( T ) )
                return std::static_pointer_cast<T>( child );
        }
        return {};
    }
protected:
    DATAMODEL_API DentalObject();
    DentalObject( DentalObject&& ) noexcept = default;
    DentalObject& operator=( DentalObject&& ) noexcept = default;

    // this ctor is public only for std::make_shared used inside clone()
    DentalObject( ProtectedStruct, const DentalObject& obj ) : DentalObject( obj ) {}

    DentalObject( const DentalObject& other ) : MR::Object( other ) {}

    DATAMODEL_API void swapBase_( MR::Object& ) override = 0;
    DATAMODEL_API void serializeFields_( Json::Value& ) const override;
    // All DentalBitSets needs to be validated. So use deserializeFieldsDental_ instead of deserializeFields_
    DATAMODEL_API virtual void deserializeFields_( const Json::Value& ) override final;
    // deserializeFields_ with validation
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& );
    DATAMODEL_API virtual GeometryDataUpdater::ValidationResult validateDataForSerialize_() const;
private:
    // set when changing xf
    bool xfChanging_ = false;
};

} // namespace DataModel
