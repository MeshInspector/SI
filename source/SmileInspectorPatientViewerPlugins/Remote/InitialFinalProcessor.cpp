#include "Processor.h"
#include "RemoteUtils.h"

#include "SmileInspectorPatientViewerPlugins/InitialFinal.h"

class InitialFinalProcessor : public Processor
{
public:
    InitialFinalProcessor();
    virtual ~InitialFinalProcessor() = default;
private:
    virtual Json::Value action( const Json::Value& json ) override;
    virtual void getState_( Json::Value& ) const override;
    virtual void setUpdateCallback( const std::function<void()> callback ) override;

    boost::signals2::scoped_connection dataConnection_;
};

namespace
{

// register processor
InitialFinalProcessor initialFinalProcessor;

} // namespace

InitialFinalProcessor::InitialFinalProcessor() : Processor( "InitialFinalProcessor" )
{}

void InitialFinalProcessor::setUpdateCallback( const std::function<void()> callback )
{
    Processor::setUpdateCallback( callback );
    dataConnection_.disconnect();
    if ( callback )
    {
        dataConnection_ = DataModel::signal().connect(
            [this]( const Event& event )
            {
                if ( event.type() == Event::Type::CaseOpened )
                    notifyChanges();
            } );
    }
}

void InitialFinalProcessor::getState_( Json::Value& json ) const
{
    Logs::trace( "InitialFinalProcessor::getState_()" );

    const bool caseOpened = DataModel::isCaseOpened();
    json["On"] = InitialFinal::instance().isEnabled();
    json["StagesCount"] = caseOpened ? DataModel::StageController::instance().getFinal().index : 0;
    // page enables its controls by this: StagesCount is 0 for case with no stages too
    json["CaseOpened"] = caseOpened;
}

Json::Value InitialFinalProcessor::action( const Json::Value& json )
{
    Logs::trace( "InitialFinalProcessor::action()" );

    if ( json["Action"].isNull() )
    {
        const std::string error = "InitialFinalProcessor:: \"Action\" type not found.";
        Logs::error( "{}", error );
        return RemoteUtils::errorJson( error );
    }
    const auto action = json["Action"].asString();
    if ( action == "On" )
    {
        InitialFinal::instance().enable();
    }
    else if ( action == "Off" )
    {
        InitialFinal::instance().disable();
    }
    else
    {
        return RemoteUtils::errorJson( "Unknown \"Action\"" );
    }
    return RemoteUtils::okJson();
}
