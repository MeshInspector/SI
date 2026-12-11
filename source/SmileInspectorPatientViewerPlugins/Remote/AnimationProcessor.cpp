#include "Processor.h"
#include "RemoteUtils.h"

#include "SmileInspectorBasicUtils/AnimationWidget.h"

class AnimationProcessor : public Processor
{
public:
    AnimationProcessor();
    virtual ~AnimationProcessor() = default;
private:
    virtual Json::Value action( const Json::Value& json ) override;
    virtual void getState_( Json::Value& ) const override;
    virtual void setUpdateCallback( const std::function<void()> callback ) override;

    boost::signals2::scoped_connection dataConnection_;
};

namespace
{

// register processor
AnimationProcessor animationProcessor;

} // namespace

AnimationProcessor::AnimationProcessor() : Processor( "AnimationProcessor" )
{}

void AnimationProcessor::setUpdateCallback( const std::function<void()> callback )
{
    Processor::setUpdateCallback( callback );
    dataConnection_.disconnect();
    if ( callback )
    {
        dataConnection_ = DataModel::signal().connect(
            [this]( const Event& event )
            {
                if ( event.type() == Event::Type::AnimationPosChanged )
                    notifyChanges();
            } );
    }
}

void AnimationProcessor::getState_( Json::Value& json ) const
{
    Logs::trace( "AnimationProcessor::getState_()" );

    const auto animation = AnimationWidget::instance();
    const float length = animation ? animation->range().second - animation->range().first : 1.f;
    json["Playing"] = animation ? animation->isPlaying() : false;
    json["Position"] = animation ? animation->getPos() / length : 1.f;
    json["FullPlayingTime"] = animation ? animation->getFullPlayingTime() : 1.f;
}

Json::Value AnimationProcessor::action( const Json::Value& json )
{
    Logs::trace( "AnimationProcessor::action()" );

    const auto animation = AnimationWidget::instance();
    std::string error;
    if ( !animation )
        error = "AnimationProcessor:: Is not initialized.";
    else if ( json["Action"].isNull() )
        error = "AnimationProcessor:: \"Action\" type not found.";

    if ( !error.empty() )
    {
        Logs::error( "{}", error );
        return RemoteUtils::errorJson( error );
    }

    const auto action = json["Action"].asString();
    if ( action == "Play" )
    {
        animation->start();
    }
    else if ( action == "Stop" )
    {
        animation->stop();
    }
    else if ( action == "SetPos" )
    {
        auto pos = json["Position"].asFloat();
        const float length = animation ? animation->range().second - animation->range().first : 1.f;
        animation->setPos( animation->range().first + pos * length );
    }
    else if ( action == "SetFullPlayingTime" )
    {
        auto sec = json["FullPlayingTime"].asFloat();
        animation->setFullPlayingTime( sec );
    }
    else
    {
        return RemoteUtils::errorJson( "Unknown \"Action\"" );
    }
    return RemoteUtils::okJson();
}
