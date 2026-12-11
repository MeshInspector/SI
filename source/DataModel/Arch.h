#pragma once
#include "exports.h"

#include "Geometry/ArchFormApproximation.h"

#include "MRMesh/MRObjectLines.h"

namespace DataModel
{

class Arch : public MR::ObjectLines
{
public:
    Arch() = default;
    Arch( Arch&& ) noexcept = default;
    Arch& operator=( Arch&& ) noexcept = default;
    virtual ~Arch() = default;

    constexpr static const char* TypeName() noexcept { return "Arch"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    Arch( ProtectedStruct, const Arch& obj ) : Arch( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    DATAMODEL_API void setArchForm( const std::shared_ptr<IArchForm>& arch );
    DATAMODEL_API std::shared_ptr<IArchForm> getArchForm() const { return arch_; }
protected:
    Arch( const Arch& ) = default;

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFields_( const Json::Value& root ) override;
private:
    std::shared_ptr<IArchForm> arch_;
};
} // namespace DataModel
