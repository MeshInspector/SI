#pragma once

#include "exports.h"

#include "DentalObject.h"
#include "JawType.h"

namespace DataModel
{

class Teeth : public DentalObject
{
public:
    DATAMODEL_API Teeth() = default;
    Teeth( Teeth&& ) noexcept = default;
    Teeth& operator=( Teeth&& ) noexcept = default;
    virtual ~Teeth() = default;

    constexpr static const char* TypeName() noexcept { return "Teeth"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    Teeth( ProtectedStruct, const Teeth& obj ) : Teeth( obj ) {}

    DATAMODEL_API std::shared_ptr<MR::Object> clone() const override;

    const JawType getJawType() const;
protected:
    Teeth( const Teeth& );

    DATAMODEL_API void swapBase_( MR::Object& other ) override;
};

} // namespace DataModel
