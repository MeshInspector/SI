#pragma once
#include "JawPair.h"

namespace DataModel
{

class Library : public JawPair
{
public:
    Library() = default;
    Library( Library&& ) noexcept = default;
    Library& operator=( Library&& ) noexcept = default;
    virtual ~Library() = default;

    constexpr static const char* TypeName() noexcept { return "Library"; }
    virtual const char* typeName() const override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    Library( ProtectedStruct, const Library& obj ) : Library( obj ) {};

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
protected:
    Library( const Library& );

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
private:
};

} // namespace DataModel
