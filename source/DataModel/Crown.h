#pragma once
#include "exports.h"

#include "DentalMeshObject.h"
#include "ToothId.h"

namespace DataModel
{

class Crown : public DentalMeshObject
{
public:
    DATAMODEL_API Crown();
    Crown( Crown&& ) noexcept = default;
    Crown& operator=( Crown&& ) noexcept = default;
    virtual ~Crown() = default;

    constexpr static const char* TypeName() noexcept { return _t( "Crown" ); }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    Crown( ProtectedStruct, const Crown& obj ) : Crown( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    const ToothID getToothID() const { return toothID_; }
    void setToothID( const ToothID toothID ) { toothID_ = toothID; }
protected:
    Crown( const Crown& );

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
private:
    ToothID toothID_;
};

} // namespace DataModel
