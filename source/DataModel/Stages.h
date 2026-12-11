#pragma once

#include "exports.h"

#include "DentalObject.h"

namespace DataModel
{

class Stages : public DentalObject
{
public:
    Stages() = default;
    Stages( Stages&& ) noexcept = default;
    Stages& operator=( Stages&& ) noexcept = default;
    virtual ~Stages() = default;

    constexpr static const char* TypeName() noexcept { return "Stages"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;

    // this ctor is public only for std::make_shared used inside clone()
    Stages( ProtectedStruct, const Stages& obj ) : Stages( obj ) {}
protected:
    Stages( const Stages& );

    DATAMODEL_API void swapBase_( MR::Object& ) override;
    DATAMODEL_API void deserializeFieldsDental_( const Json::Value& root ) override;
    DATAMODEL_API void serializeFields_( Json::Value& root ) const override;
};

} // namespace DataModel
