#pragma once

#include "exports.h"

#include "DentalObject.h"

namespace DataModel
{

class Stage : public DentalObject
{
public:
    Stage() = default;
    Stage( Stage&& ) noexcept = default;
    Stage& operator=( Stage&& ) noexcept = default;
    virtual ~Stage() = default;

    constexpr static const char* TypeName() noexcept { return "Stage"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;

    // this ctor is public only for std::make_shared used inside clone()
    Stage( ProtectedStruct, const Stage& obj ) : Stage( obj ) {}

    int getStageIndex() const { return stageIndex_; }
    void setStageIndex( int stageIndex ) { stageIndex_ = stageIndex; }
protected:
    Stage( const Stage& other );

    DATAMODEL_API void swapBase_( MR::Object& ) override;
    DATAMODEL_API void deserializeFieldsDental_( const Json::Value& root ) override;
    DATAMODEL_API void serializeFields_( Json::Value& root ) const override;

    int stageIndex_;
};

} // namespace DataModel
