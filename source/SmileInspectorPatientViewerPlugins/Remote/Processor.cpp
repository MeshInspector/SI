#include "Processor.h"

#include "RemoteController.h"
#include "RemoteUtils.h"

Processor::Processor( const std::string& name ) : name_( name )
{
    RemoteController::instance().registerProcessor( this );
}

Json::Value Processor::getState() const
{
    Json::Value node;
    node[RemoteUtils::ProcessorTagName] = name_;
    getState_( node );
    return node;
}

void Processor::setUpdateCallback( const std::function<void()> callback )
{
    updateCallback_ = callback;
}

void Processor::notifyChanges() const
{
    if ( updateCallback_ )
        updateCallback_();
}
