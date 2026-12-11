#pragma once
#include "exports.h"

#include "DentalMeshObject.h"
#include "JawType.h"

namespace DataModel
{

class Nightguard : public DentalMeshObject
{
public:
    DATAMODEL_API Nightguard();
    Nightguard( Nightguard&& ) noexcept = default;
    Nightguard& operator=( Nightguard&& ) noexcept = default;
    virtual ~Nightguard() = default;

    constexpr static const char* TypeName() noexcept { return "Nightguard"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;
    DATAMODEL_API JawType getJawType() const;
protected:
    Nightguard( const Nightguard& ) = default;
    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
public:
    // this ctor is public only for std::make_shared used inside clone()
    Nightguard( ProtectedStruct, const Nightguard& obj ) : Nightguard( obj ) {}
};

} // namespace DataModel
