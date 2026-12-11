#pragma once

#include "exports.h"

#include "DentalObject.h"
#include "JawType.h"

namespace DataModel
{

class VeneerUnits : public DentalObject
{
public:
    DATAMODEL_API VeneerUnits() = default;
    VeneerUnits( VeneerUnits&& ) noexcept = default;
    VeneerUnits& operator=( VeneerUnits&& ) noexcept = default;
    virtual ~VeneerUnits() = default;

    constexpr static const char* TypeName() noexcept { return "VeneerUnits"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    VeneerUnits( ProtectedStruct, const VeneerUnits& obj ) : VeneerUnits( obj ) {}

    DATAMODEL_API std::shared_ptr<MR::Object> clone() const override;

    const JawType getJawType() const;
    DATAMODEL_API std::string getLibraryName() const;
    DATAMODEL_API void setLibraryName( const std::string& );
protected:
    VeneerUnits( const VeneerUnits& );

    DATAMODEL_API void swapBase_( MR::Object& other ) override;
    DATAMODEL_API void serializeFields_( Json::Value& ) const override;
    DATAMODEL_API void deserializeFieldsDental_( const Json::Value& ) override;
private:
    std::string libraryName_;
};

} // namespace DataModel
