#pragma once
#include "exports.h"

#include "DentalMeshObject.h"
#include "JawType.h"

namespace DataModel
{

class VeneerMinimumThickness : public DentalMeshObject
{
public:
    DATAMODEL_API VeneerMinimumThickness();
    VeneerMinimumThickness( VeneerMinimumThickness&& ) noexcept = default;
    VeneerMinimumThickness& operator=( VeneerMinimumThickness&& ) noexcept = default;
    virtual ~VeneerMinimumThickness() = default;

    constexpr static const char* TypeName() noexcept { return "VeneerMinimumThickness"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    VeneerMinimumThickness( ProtectedStruct, const VeneerMinimumThickness& obj ) : VeneerMinimumThickness( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;
    const JawType getJawType() const;
    [[deprecated]] DATAMODEL_API virtual void setMesh( std::shared_ptr<MR::Mesh> mesh ) override;
    DATAMODEL_API virtual void setMesh( std::shared_ptr<MR::Mesh> mesh, float thickness );
    float thickness() const { return thickness_; }
protected:
    float thickness_ = -1.f;
    VeneerMinimumThickness( const VeneerMinimumThickness& ) = default;
    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
};

} // namespace DataModel
