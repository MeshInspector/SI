#pragma once

class ToothDirectionsGraphics : public DataModel::DentalObject, public DataModel::SerializationPreventer
{
public:
    ToothDirectionsGraphics();

    ToothDirectionsGraphics( ToothDirectionsGraphics&& ) noexcept = default;
    ToothDirectionsGraphics& operator=( ToothDirectionsGraphics&& ) noexcept = default;
    virtual ~ToothDirectionsGraphics() = default;

    constexpr static const char* TypeName() noexcept { return "ToothDirectionsGraphics"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    ToothDirectionsGraphics( ProtectedStruct, const ToothDirectionsGraphics& obj ) : ToothDirectionsGraphics( obj ) {}

    ToothDirectionsGraphics( const ToothDirectionsGraphics& other ) : DentalObject( other ) {}
    virtual std::shared_ptr<MR::Object> clone() const override;
    virtual std::shared_ptr<MR::Object> shallowClone() const override;
    virtual void swapBase_( MR::Object& other ) override;
};
