#include "Jaw.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Jaw )

Jaw::Jaw( const Jaw& other ) : DentalObject( other )
{
    type_ = other.type_;
    articulation_ = other.articulation_;
    cbctTransform_ = other.cbctTransform_;
    alignedToCbct_ = other.alignedToCbct_;
    gingivaType_ = other.gingivaType_;
    gingivaBase_ = other.gingivaBase_;
}

std::shared_ptr<MR::Object> Jaw::clone() const
{
    auto res = std::make_shared<Jaw>( ProtectedStruct{}, *this );
    return res;
};

void Jaw::setArticulation( const MR::AffineXf3f& articulation )
{
    articulation_ = articulation;
};

void Jaw::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Jaw>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void Jaw::serializeFields_( Json::Value& root ) const
{
    DentalObject::serializeFields_( root );

    root["JawType"] = MLHelpers::JsonReflection::serializeObject( type_ );
    if ( articulation_ )
        root["Articulation"] = MLHelpers::JsonReflection::serializeObject( *articulation_ );
    root["CbctTransform"] = MLHelpers::JsonReflection::serializeObject( cbctTransform_ );
    root["AlignedToCbct"] = alignedToCbct_;
    root["GingivaType"] = MLHelpers::JsonReflection::serializeObject( gingivaType_ );
    if ( gingivaBase_ )
        root["GingivaBase"] = MLHelpers::JsonReflection::serializeObject( *gingivaBase_ );
}

void Jaw::deserializeFieldsDental_( const Json::Value& root )
{
    DentalObject::deserializeFieldsDental_( root );

    MLHelpers::JsonReflection::deserializeObject( type_, root["JawType"] );
    if ( root.isMember( "Articulation" ) )
    {
        MR::AffineXf3f articulation;
        MLHelpers::JsonReflection::deserializeObject( articulation, root["Articulation"] );
        articulation_ = articulation;
    }

    if ( root.isMember( "CbctTransform" ) )
        MLHelpers::JsonReflection::deserializeObject( cbctTransform_, root["CbctTransform"] );

    if ( root.isMember( "AlignedToCbct" ) )
        alignedToCbct_ = root["AlignedToCbct"].asBool();

    // Cases saved before the real gingiva carry no type at all, and those are all fake-gingiva cases.
    gingivaType_ = GingivaType::FakeGingiva;
    if ( root["GingivaType"].isString() )
    {
        // read by hand: the reflection throws on a type a newer build added, and the case would not open
        const std::string savedGingivaType = root["GingivaType"].asString();
        if ( const auto gingivaType = magic_enum::enum_cast<GingivaType>( savedGingivaType ) )
            gingivaType_ = *gingivaType;
        else
            Logs::warn( "Jaw: unknown gingiva type '{}', the fake gingiva is used", savedGingivaType );
    }

    gingivaBase_.reset();
    if ( root.isMember( "GingivaBase" ) )
    {
        GingivaBaseSettings gingivaBase;
        MLHelpers::JsonReflection::deserializeObject( gingivaBase, root["GingivaBase"] );
        gingivaBase_ = gingivaBase;
    }
}

} // namespace DataModel
