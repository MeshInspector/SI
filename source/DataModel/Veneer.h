#pragma once
#include "exports.h"

#include "DentalMeshObject.h"
#include "JawType.h"

namespace DataModel
{

class Veneer : public DentalMeshObject
{
public:
    DATAMODEL_API Veneer();
    Veneer( Veneer&& ) noexcept = default;
    Veneer& operator=( Veneer&& ) noexcept = default;
    virtual ~Veneer() = default;

    constexpr static const char* TypeName() noexcept { return "Veneer"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    Veneer( ProtectedStruct, const Veneer& obj ) : Veneer( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;
    DATAMODEL_API const JawType getJawType() const;

    DATAMODEL_API virtual void onGeometryChanged(
        const std::shared_ptr<DentalMeshObject::DentalDataWithMesh>& backup ) override;
protected:
    Veneer( const Veneer& ) = default;

    DATAMODEL_API bool allowsScalingXfByDefault_() const override { return true; }

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
};

} // namespace DataModel
