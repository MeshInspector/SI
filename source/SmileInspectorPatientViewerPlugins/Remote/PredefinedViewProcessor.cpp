#include "Processor.h"
#include "RemoteUtils.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"

class PredefinedViewProcessor : public Processor
{
public:
    PredefinedViewProcessor();
    virtual ~PredefinedViewProcessor() = default;
private:
    virtual Json::Value action( const Json::Value& json ) override;
    virtual void getState_( Json::Value& ) const override;
};

namespace
{

// register processor
PredefinedViewProcessor predefinedViewProcessor;

} // namespace

PredefinedViewProcessor::PredefinedViewProcessor() : Processor( "PredefinedViewProcessor" )
{}

void PredefinedViewProcessor::getState_( Json::Value& ) const
{
    Logs::trace( "PredefinedViewProcessor::getState_()" );
}

Json::Value PredefinedViewProcessor::action( const Json::Value& json )
{
    Logs::trace( "PredefinedViewProcessor::action()" );

    if ( json["Action"].isNull() )
    {
        const std::string error = "PredefinedViewProcessor:: \"Action\" type not found.";
        Logs::error( "{}", error );
        return RemoteUtils::errorJson( error );
    }
    const auto action = json["Action"].asString();
    if ( action == "Top" )
    {
        for ( const auto& viewport : MR::Viewer::instance()->viewport_list )
            CameraUtils::setTopView( viewport.id );
    }
    else if ( action == "Bottom" )
    {
        for ( const auto& viewport : MR::Viewer::instance()->viewport_list )
            CameraUtils::setBottomView( viewport.id );
    }
    else if ( action == "Front" )
    {
        for ( const auto& viewport : MR::Viewer::instance()->viewport_list )
            CameraUtils::setFrontView( viewport.id );
    }
    else if ( action == "Back" )
    {
        for ( const auto& viewport : MR::Viewer::instance()->viewport_list )
            CameraUtils::setBackView( viewport.id );
    }
    else if ( action == "Right" )
    {
        for ( const auto& viewport : MR::Viewer::instance()->viewport_list )
            CameraUtils::setRightView( viewport.id );
    }
    else if ( action == "Left" )
    {
        for ( const auto& viewport : MR::Viewer::instance()->viewport_list )
            CameraUtils::setLeftView( viewport.id );
    }
    else if ( action == "ChinUp" )
    {
        for ( const auto& viewport : MR::Viewer::instance()->viewport_list )
            CameraUtils::setChinUpView( viewport.id );
    }
    else
    {
        return RemoteUtils::errorJson( "Unknown \"Action\"" );
    }
    return RemoteUtils::okJson();
}
