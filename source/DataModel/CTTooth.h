#pragma once
#include "exports.h"

#include "DentalMeshObject.h"
#include "JawPair.h"
#include "ToothId.h"

namespace DataModel
{

// What produced the mesh of a CT tooth; roots of different origin are smoothed differently when attached.
enum class CTToothOrigin
{
    Manual, // extracted from the CBCT by seeds in CBCT Segmentation
    AI // received from the AI CBCT segmentation service
};

// Cases saved before origins existed have no such field; their CT teeth load as Manual.
inline CTToothOrigin adl_defaultDeserializedEnumValue( CTToothOrigin )
{
    return CTToothOrigin::Manual;
}

class CTTooth : public DentalMeshObject
{
public:
    DATAMODEL_API CTTooth();
    CTTooth( CTTooth&& ) noexcept = default;
    CTTooth& operator=( CTTooth&& ) noexcept = default;
    virtual ~CTTooth() = default;

    constexpr static const char* TypeName() noexcept { return "CTTooth"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    CTTooth( ProtectedStruct, const CTTooth& obj ) : CTTooth( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    DATAMODEL_API const ToothID getToothID() const;
    DATAMODEL_API void setToothID( const ToothID toothID );

    DATAMODEL_API bool isAccepted() const;
    DATAMODEL_API void setAccepted( bool accepted );

    DATAMODEL_API CTToothOrigin getOrigin() const;
    DATAMODEL_API void setOrigin( CTToothOrigin origin );
protected:
    CTTooth( const CTTooth& );

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
private:
    ToothID toothID_;
    bool accepted_ = false;
    CTToothOrigin origin_ = CTToothOrigin::Manual;
};

} // namespace DataModel
