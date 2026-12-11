#pragma once

#include "DentalObject.h"
#include "JawType.h"

namespace DataModel
{

class Pontics : public DentalObject
{
public:
    Pontics() = default;
    Pontics( Pontics&& ) noexcept = default;
    Pontics& operator=( Pontics&& ) noexcept = default;
    virtual ~Pontics() = default;

    constexpr static const char* TypeName() noexcept { return "Pontics"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    Pontics( ProtectedStruct, const Pontics& obj ) : Pontics( obj ) {}

    virtual std::shared_ptr<MR::Object> clone() const override;

    JawType getJawType() const;
protected:
    Pontics( const Pontics& );

    virtual void swapBase_( MR::Object& other ) override;
};

} // namespace DataModel
