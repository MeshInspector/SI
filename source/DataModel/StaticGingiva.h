#pragma once
#include "exports.h"

#include "Gingiva.h"

namespace DataModel
{

class StaticGingiva : public Gingiva
{
public:
    DATAMODEL_API StaticGingiva();
    StaticGingiva( StaticGingiva&& ) noexcept = default;
    StaticGingiva& operator=( StaticGingiva&& ) noexcept = default;
    virtual ~StaticGingiva() = default;

    constexpr static const char* TypeName() noexcept { return "StaticGingiva"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    StaticGingiva( ProtectedStruct, const StaticGingiva& obj ) : StaticGingiva( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;
protected:
    StaticGingiva( const StaticGingiva& other );

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
};

} // namespace DataModel
