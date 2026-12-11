#pragma once

#include "DentalMeshObject.h"
#include "JawType.h"

namespace DataModel
{

class OriginalScan : public DentalMeshObject
{
public:
    OriginalScan();
    OriginalScan( OriginalScan&& ) noexcept = default;
    OriginalScan& operator=( OriginalScan&& ) noexcept = default;
    virtual ~OriginalScan() = default;

    constexpr static const char* TypeName() noexcept { return "OriginalScan"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    OriginalScan( ProtectedStruct, const OriginalScan& obj ) : OriginalScan( obj ) {}

    virtual std::shared_ptr<MR::Object> clone() const override;
    virtual std::shared_ptr<Object> shallowClone() const override;

    virtual void resetDentalData() override;

    const JawType getJawType() const { return type_; }
    void setJawType( const JawType type ) { type_ = type; }

    // The mesh stays as it was loaded: an xf baked into the mesh of the jaw scan is added to the xf of this
    // object instead, which keeps the two in place over each other. Saved under a key of its own
    void addBakedXf( const MR::AffineXf3f& bakedXf ) { setXf( bakedXf * xf() ); }
protected:
    OriginalScan( const OriginalScan& );

    virtual void swapBase_( MR::Object& other ) override;
    virtual void serializeFields_( Json::Value& root ) const override;
    virtual void deserializeFieldsDental_( const Json::Value& root ) override;
private:
    friend class Case;
    void setOriginalMesh_( std::shared_ptr<MR::Mesh> mesh ) { DentalMeshObject::setMesh( mesh ); }

    JawType type_ = JawType::Unknown;
};

} // namespace DataModel
