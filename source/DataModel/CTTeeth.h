#pragma once

#include "exports.h"

#include "DentalObject.h"
#include "JawType.h"

namespace DataModel
{

class CTTeeth : public DentalObject
{
public:
    DATAMODEL_API CTTeeth() = default;
    CTTeeth( CTTeeth&& ) noexcept = default;
    CTTeeth& operator=( CTTeeth&& ) noexcept = default;
    virtual ~CTTeeth() = default;

    constexpr static const char* TypeName() noexcept { return "CTTeeth"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    CTTeeth( ProtectedStruct, const CTTeeth& obj ) : CTTeeth( obj ) {}

    DATAMODEL_API std::shared_ptr<MR::Object> clone() const override;

    const JawType getJawType() const;
protected:
    CTTeeth( const CTTeeth& );

    DATAMODEL_API void swapBase_( MR::Object& other ) override;
};

} // namespace DataModel
