#include "Pontic.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Pontic )

std::shared_ptr<Pontic> Pontic::fromTooth( const std::shared_ptr<const Tooth>& tooth )
{
    if ( !tooth )
    {
        return {};
    }
    auto pontic = std::make_shared<DataModel::Pontic>();
    pontic->copyInternalData_( *tooth );
    if ( tooth->meshPtr() )
        pontic->setMesh_( std::make_shared<MR::Mesh>( *tooth->meshPtr() ) );
    return pontic;
}

Pontic::Pontic( const Pontic& other ) : Tooth( other )
{
    beginStage_ = other.beginStage_;
    endStage_ = other.endStage_;
    nextNeighborId_ = other.nextNeighborId_;
    prevNeighborId_ = other.prevNeighborId_;
}

JawType Pontic::getJawType() const
{
    return getToothID().jawType();
}

void Pontic::setPresenceStages( int beginStage, int endStage )
{
    beginStage_ = beginStage;
    endStage_ = endStage;
}

std::pair<int, int> Pontic::getPresenceStages() const
{
    return { beginStage_, endStage_ };
}

bool Pontic::isPresentOnStage( int stageIndex ) const
{
    return stageIndex >= beginStage_ && stageIndex <= endStage_;
}

std::shared_ptr<MR::Object> Pontic::clone() const
{
    auto res = std::make_shared<Pontic>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> Pontic::shallowClone() const
{
    auto res = std::make_shared<Pontic>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

void Pontic::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Pontic>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void Pontic::serializeFields_( Json::Value& root ) const
{
    Tooth::serializeFields_( root );
    if ( nextNeighborId_.isValid() )
        root["NextNeighborId"] = MLHelpers::JsonReflection::serializeObject( nextNeighborId_ );
    if ( prevNeighborId_.isValid() )
        root["PrevNeighborId"] = MLHelpers::JsonReflection::serializeObject( prevNeighborId_ );
    root["BeginStage"] = beginStage_;
    root["EndStage"] = endStage_;
}

void Pontic::deserializeFieldsDental_( const Json::Value& root )
{
    Tooth::deserializeFieldsDental_( root );
    if ( root.isMember( "PrevNeighborId" ) )
    {
        int fdi = root["PrevNeighborId"].asInt();
        if ( ToothID::isValidFDI( fdi ) )
            prevNeighborId_ = ToothID::fromFdi( fdi );
    }
    if ( root.isMember( "NextNeighborId" ) )
    {
        int fdi = root["NextNeighborId"].asInt();
        if ( ToothID::isValidFDI( fdi ) )
            nextNeighborId_ = ToothID::fromFdi( fdi );
    }
    if ( root.isMember( "BeginStage" ) )
        beginStage_ = root["BeginStage"].asInt();
    if ( root.isMember( "EndStage" ) )
        endStage_ = root["EndStage"].asInt();
}

void Pontic::setPrevNeighborId( ToothID id )
{
    prevNeighborId_ = id;
}

ToothID Pontic::getPrevNeighborId() const
{
    return prevNeighborId_;
}

void Pontic::setNextNeighborId( ToothID id )
{
    nextNeighborId_ = id;
}

ToothID Pontic::getNextNeighborId() const
{
    return nextNeighborId_;
}

} // namespace DataModel
