#include "RealGingiva.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( RealGingiva )

RealGingiva::RealGingiva() : Gingiva()
{
    setLocked( true );
}

std::shared_ptr<MR::Object> RealGingiva::clone() const
{
    auto res = std::make_shared<RealGingiva>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    res->setCreases( data_.creases );
    return res;
}

std::shared_ptr<MR::Object> RealGingiva::shallowClone() const
{
    auto res = std::make_shared<RealGingiva>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

std::shared_ptr<ZeroStageGingiva> RealGingiva::getZeroStage() const
{
    return const_cast<RealGingiva*>( this )->find<ZeroStageGingiva>();
}

void RealGingiva::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<RealGingiva>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
}

void RealGingiva::serializeFields_( Json::Value& root ) const
{
    Gingiva::serializeFields_( root );
    root["DeformerType"] = MLHelpers::JsonReflection::serializeObject( deformerType_ );
    root["DeformerParams"] = MLHelpers::JsonReflection::serializeObject( deformerParams_ );
}

void RealGingiva::deserializeFieldsDental_( const Json::Value& root )
{
    Gingiva::deserializeFieldsDental_( root );
    if ( root["DeformerType"].isString() )
    {
        // read by hand: the reflection throws on a deformer a newer build added, and the case would not open
        const std::string savedDeformerType = root["DeformerType"].asString();
        if ( const auto deformerType = magic_enum::enum_cast<GingivaDeformerType>( savedDeformerType ) )
            deformerType_ = *deformerType;
        else
            Logs::warn( "RealGingiva: unknown deformer '{}', the static one is used", savedDeformerType );
    }
    // the config's for what the case lacks, so the tuning gains or loses a field without a new case version
    deformerParams_ = loadDeformerParams();
    if ( root.isMember( "DeformerParams" ) )
        MLHelpers::JsonReflection::deserializeObject<
            MLHelpers::JsonReflection::Flags::allowMissingItems | MLHelpers::JsonReflection::Flags::allowUnusedItems>(
            deformerParams_, root["DeformerParams"] );
}

} // namespace DataModel
