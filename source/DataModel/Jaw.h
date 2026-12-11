#pragma once
#include "exports.h"

#include "DentalObject.h"
#include "GingivaBaseSettings.h"
#include "GingivaType.h"
#include "JawType.h"

namespace DataModel
{

class Jaw : public DentalObject
{
public:
    DATAMODEL_API Jaw() = default;
    Jaw( Jaw&& ) noexcept = default;
    Jaw& operator=( Jaw&& ) noexcept = default;
    virtual ~Jaw() = default;

    constexpr static const char* TypeName() noexcept { return "Jaw"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    Jaw( ProtectedStruct, const Jaw& obj ) : Jaw( obj ) {}

    DATAMODEL_API std::shared_ptr<MR::Object> clone() const override;

    const JawType getJawType() const { return type_; }
    void setJawType( const JawType type )
    {
        type_ = type;
        name_ = ( type_ == JawType::Upper ? "JawUpper" : "JawLower" );
    }

    MR::AffineXf3f getArticulation() const { return articulation_.value_or( MR::AffineXf3f{} ); }
    DATAMODEL_API void setArticulation( const MR::AffineXf3f& articulation );
    // Applying the articulation bakes it into the mesh and leaves the identity, which a jaw starts with
    bool isArticulated() const { return articulation_.has_value(); }
    // Back to a jaw that was never articulated - what an undo of the first articulation puts back
    void resetArticulation() { articulation_.reset(); }

    const MR::AffineXf3f& getCbctTransform() const { return cbctTransform_; }
    void setCbctTransform( const MR::AffineXf3f& cbctTransform ) { cbctTransform_ = cbctTransform; }

    bool isAlignedToCbct() const { return alignedToCbct_; }
    void setAlignedToCbct( bool aligned ) { alignedToCbct_ = aligned; }

    // Which gingiva model this jaw is built with; a new jaw gets getDefaultGingivaType( caseType ).
    GingivaType getGingivaType() const { return gingivaType_; }
    void setGingivaType( const GingivaType gingivaType ) { gingivaType_ = gingivaType; }

    // The base both gingiva models stand on; none in a case saved before the jaw kept it.
    const std::optional<GingivaBaseSettings>& getGingivaBase() const { return gingivaBase_; }
    void setGingivaBase( const GingivaBaseSettings& gingivaBase ) { gingivaBase_ = gingivaBase; }
protected:
    Jaw( const Jaw& );

    DATAMODEL_API void swapBase_( MR::Object& other ) override;
    DATAMODEL_API void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API void deserializeFieldsDental_( const Json::Value& root ) override;
private:
    JawType type_ = JawType::Unknown;
    std::optional<MR::AffineXf3f> articulation_;
    MR::AffineXf3f cbctTransform_;
    bool alignedToCbct_ = false;
    GingivaType gingivaType_ = GingivaType::FakeGingiva;
    std::optional<GingivaBaseSettings> gingivaBase_;
};

} // namespace DataModel
