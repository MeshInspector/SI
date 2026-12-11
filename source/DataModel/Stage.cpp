#include "Stage.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Stage )

Stage::Stage( const Stage& other ) : DentalObject( other ), stageIndex_( other.stageIndex_ )
{}

std::shared_ptr<MR::Object> Stage::clone() const
{
    auto res = std::make_shared<Stage>( ProtectedStruct{}, *this );
    return res;
};

void Stage::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Stage>() )
    {
        std::swap( *static_cast<MR::Object*>( this ), other );
        std::swap( stageIndex_, otherObject->stageIndex_ );
    }
    else
    {
        assert( false );
    }
}

void Stage::deserializeFieldsDental_( const Json::Value& root )
{
    DentalObject::deserializeFieldsDental_( root );
    if ( root["StageIndex"].isInt() )
    {
        stageIndex_ = root["StageIndex"].asInt();
    }
}

void Stage::serializeFields_( Json::Value& root ) const
{
    DentalObject::serializeFields_( root );
    root["Type"].append( Stage::TypeName() );
    root["StageIndex"] = stageIndex_;
}

} // namespace DataModel
