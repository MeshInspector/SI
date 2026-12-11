#pragma once
#include "exports.h"

#include "Gingiva.h"

namespace DataModel
{

class StageGingiva : public Gingiva
{
public:
    DATAMODEL_API StageGingiva();
    StageGingiva( StageGingiva&& ) noexcept = default;
    StageGingiva& operator=( StageGingiva&& ) noexcept = default;
    virtual ~StageGingiva() = default;

    constexpr static const char* TypeName() noexcept { return "StageGingiva"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    StageGingiva( ProtectedStruct, const StageGingiva& obj ) : StageGingiva( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;
protected:
    StageGingiva( const StageGingiva& other );

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
};

} // namespace DataModel
