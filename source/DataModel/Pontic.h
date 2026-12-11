#pragma once
#include "exports.h"

#include "JawPair.h"
#include "Tooth.h"

namespace DataModel
{

class Pontic : public Tooth
{
public:
    Pontic() noexcept = default;
    Pontic( Pontic&& ) noexcept = default;
    Pontic& operator=( Pontic&& ) noexcept = default;
    virtual ~Pontic() = default;

    DATAMODEL_API static std::shared_ptr<Pontic> fromTooth( const std::shared_ptr<const Tooth>& tooth );

    constexpr static const char* TypeName() noexcept { return _t( "Pontic" ); }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    Pontic( ProtectedStruct, const Pontic& obj ) : Pontic( obj ) {}
    DATAMODEL_API JawType getJawType() const;

    DATAMODEL_API void setPresenceStages( int beginStage, int endStage );
    DATAMODEL_API std::pair<int, int> getPresenceStages() const;
    DATAMODEL_API bool isPresentOnStage( int stageIndex ) const;

    DATAMODEL_API void setPrevNeighborId( ToothID id );
    DATAMODEL_API ToothID getPrevNeighborId() const;

    DATAMODEL_API void setNextNeighborId( ToothID id );
    DATAMODEL_API ToothID getNextNeighborId() const;

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;
    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
protected:
    Pontic( const Pontic& );

    DATAMODEL_API bool allowsScalingXfByDefault_() const override { return true; }
private:
    int beginStage_ = 0;
    int endStage_ = INT_MAX;
    ToothID nextNeighborId_;
    ToothID prevNeighborId_;
};

} // namespace DataModel
