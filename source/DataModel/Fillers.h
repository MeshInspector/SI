#pragma once
#include "exports.h"

#include "DentalObject.h"
#include "JawType.h"

namespace DataModel
{

class Fillers : public DentalObject
{
public:
    Fillers() = default;
    Fillers( Fillers&& ) noexcept = default;
    Fillers& operator=( Fillers&& ) noexcept = default;
    virtual ~Fillers() = default;

    constexpr static const char* TypeName() noexcept { return "Fillers"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    Fillers( ProtectedStruct, const Fillers& obj ) : Fillers( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;

    const JawType getJawType() const;
protected:
    Fillers( const Fillers& );

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
};

} // namespace DataModel
