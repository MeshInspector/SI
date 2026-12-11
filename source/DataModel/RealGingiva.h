#pragma once
#include "exports.h"

#include "Gingiva.h"
#include "IGingivaDeformer.h"
#include "RealGingivaParams.h"
#include "ZeroStageGingiva.h"

namespace DataModel
{

// Gingiva from the scan: the case keeps its zero stage and tuned deformer; mesh() is the unsaved stage on screen.
class RealGingiva : public Gingiva
{
public:
    DATAMODEL_API RealGingiva();
    RealGingiva( RealGingiva&& ) noexcept = default;
    RealGingiva& operator=( RealGingiva&& ) noexcept = default;
    virtual ~RealGingiva() = default;

    constexpr static const char* TypeName() noexcept { return "RealGingiva"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    RealGingiva( ProtectedStruct, const RealGingiva& obj ) : RealGingiva( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    // The zero-stage model, set once by DataModel::makeRealGingiva.
    DATAMODEL_API std::shared_ptr<ZeroStageGingiva> getZeroStage() const;

    GingivaDeformerType getDeformerType() const { return deformerType_; }
    void setDeformerType( const GingivaDeformerType deformerType ) { deformerType_ = deformerType; }

    const DeformerParams& getDeformerParams() const { return deformerParams_; }
    void setDeformerParams( const DeformerParams& deformerParams ) { deformerParams_ = deformerParams; }
protected:
    RealGingiva( const RealGingiva& other ) = default;

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
private:
    GingivaDeformerType deformerType_ = GingivaDeformerType::Static;
    DeformerParams deformerParams_;
};

} // namespace DataModel
