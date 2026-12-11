#include "PonticSetupPluginHistoryAction.h"

#include "PonticSetupPlugin.h"

#include "DataModel/Pontic.h"

AddPontic::AddPontic( std::shared_ptr<DataModel::Pontic> pontic, PonticSetupPlugin& plugin ) : plugin_( plugin )
{
    if ( !pontic )
        return;
    jawPair_ = DataModel::getActiveJawPair();
    if ( jawPair_ )
        if ( DataModel::addPontic( jawPair_, pontic ) )
            pontic_ = pontic;
}

std::string AddPontic::name() const
{
    return "Add Pontic";
}

void AddPontic::action( Type actionType )
{
    if ( jawPair_ && pontic_ )
    {
        if ( actionType == Type::Undo )
        {
            DataModel::removePontic( jawPair_, pontic_->getToothID() );
            plugin_.pontic_.reset();
        }
        else if ( actionType == Type::Redo )
        {
            DataModel::addPontic( jawPair_, pontic_ );
            plugin_.pontic_ = pontic_;
        }
    }
}

size_t AddPontic::heapBytes() const
{
    return 2 * sizeof( std::shared_ptr<DataModel::Pontic> ) + sizeof( PonticSetupPlugin& );
}

RemovePontic::RemovePontic( std::shared_ptr<DataModel::Pontic> pontic, PonticSetupPlugin& plugin ) : plugin_( plugin )
{
    if ( !pontic )
        return;
    jawPair_ = DataModel::getActiveJawPair();
    if ( jawPair_ )
    {
        DataModel::removePontic( jawPair_, pontic->getToothID() );
        wasSelected_ = plugin_.pontic_ == pontic;
        if ( wasSelected_ )
            plugin_.pontic_.reset();
        pontic_ = pontic;
    }
}

std::string RemovePontic::name() const
{
    return "Remove Pontic";
}

void RemovePontic::action( Type actionType )
{
    if ( jawPair_ && pontic_ )
    {
        if ( actionType == Type::Redo )
        {
            DataModel::removePontic( jawPair_, pontic_->getToothID() );
            if ( plugin_.pontic_ == pontic_ )
                plugin_.pontic_.reset();
        }
        else if ( actionType == Type::Undo )
        {
            DataModel::addPontic( jawPair_, pontic_ );
            if ( wasSelected_ )
            {
                plugin_.pontic_ = pontic_;
                plugin_.onActivatePontic_( false );
            }
        }
        plugin_.updateComboLists_();
    }
}

size_t RemovePontic::heapBytes() const
{
    return 2 * sizeof( std::shared_ptr<DataModel::Pontic> ) + sizeof( PonticSetupPlugin& );
}
