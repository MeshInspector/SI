#pragma once

#include "DentalObject.h"
#include "JawType.h"

namespace DataModel
{

class Crowns : public DentalObject
{
public:
    Crowns() = default;
    Crowns( Crowns&& ) noexcept = default;
    Crowns& operator=( Crowns&& ) noexcept = default;
    virtual ~Crowns() = default;

    constexpr static const char* TypeName() noexcept { return "Crowns"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    Crowns( ProtectedStruct, const Crowns& obj ) : Crowns( obj ) {}

    virtual std::shared_ptr<MR::Object> clone() const override;

    const JawType getJawType() const;
protected:
    Crowns( const Crowns& );

    virtual void swapBase_( MR::Object& other ) override;
};

} // namespace DataModel
