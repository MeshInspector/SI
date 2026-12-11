#pragma once
#include "exports.h"

#include "PrintableModel.h"

namespace DataModel
{

class PrintableMatrix : public PrintableModel
{
public:
    DATAMODEL_API PrintableMatrix();
    PrintableMatrix( PrintableMatrix&& ) noexcept = default;
    PrintableMatrix& operator=( PrintableMatrix&& ) noexcept = default;
    virtual ~PrintableMatrix() = default;

    constexpr static const char* TypeName() noexcept { return "PrintableMatrix"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    PrintableMatrix( ProtectedStruct, const PrintableMatrix& obj ) : PrintableModel( obj ) {}
};

} // namespace DataModel
