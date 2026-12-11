#pragma once
#include "exports.h"

#include "DentalMeshObject.h"
#include "JawType.h"

namespace DataModel
{

class SkullBone : public DentalMeshObject
{
public:
    SkullBone() = default;
    SkullBone( SkullBone&& ) noexcept = default;
    SkullBone& operator=( SkullBone&& ) noexcept = default;
    virtual ~SkullBone() = default;

    constexpr static const char* TypeName() noexcept { return "SkullBone"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    SkullBone( ProtectedStruct, const SkullBone& obj ) : SkullBone( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    const JawType getJawType() const;
protected:
    SkullBone( const SkullBone& );

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
};

} // namespace DataModel
