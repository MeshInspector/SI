#include "PonticUpdatePlugin.h"

#include "PonticPositioner.h"

#include "DataModel/Pontic.h"

#include "MRViewer/MRRibbonSchema.h"

// #pragma optimize( "", off )

namespace
{
PonticUpdatePlugin* sInstance{ nullptr };
}

PonticUpdatePlugin::PonticUpdatePlugin()
{
    sInstance = this;
}

PonticUpdatePlugin::~PonticUpdatePlugin()
{
    dataConnection_.disconnect();
    historyConnection_.disconnect();
    sInstance = nullptr;
}

PonticUpdatePlugin* PonticUpdatePlugin::instance()
{
    return sInstance;
}

void PonticUpdatePlugin::init( MR::Viewer* _viewer )
{
    MR::ViewerPlugin::init( _viewer );
    if ( auto it = MR::RibbonSchemaHolder::schema().items.find( "Pontic Setup" );
         it != MR::RibbonSchemaHolder::schema().items.end() )
    {
        if ( auto viewerPlugin = std::dynamic_pointer_cast<MR::ViewerPlugin>( it->second.item ) )
        {
            ponticSetupPlugin_ = viewerPlugin;
            ponticSetupPlugin_->init( _viewer );
        }
    }
    historyConnection_ = MR::getViewerInstance().getGlobalHistoryStore()->changedSignal.connect(
        [this]( const MR::HistoryStore&, MR::HistoryStore::ChangeType type, std::shared_ptr<MR::HistoryAction> )
        {
            if ( type == MR::HistoryStore::ChangeType::PreUndo || type == MR::HistoryStore::ChangeType::PreRedo )
            {
                skipRecalc_ = true;
            }
            if ( type == MR::HistoryStore::ChangeType::PostUndo || type == MR::HistoryStore::ChangeType::PostRedo )
            {
                skipRecalc_ = false;
            }
        } );
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( skipRecalc_ )
            {
                return;
            }
            auto jawPair = DataModel::getActiveJawPair();
            auto pontics = DataModel::getPontics( jawPair );
            DentalBitset teethIds;
            if ( event.type() == Event::Type::TeethStagingChanged )
            {
                if ( const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
                {
                    const auto& movedTeeth = eventData->toothIds;
                    for ( auto ponticItr : pontics )
                    {
                        auto& pontic = *ponticItr;
                        auto nextId = pontic->getNextNeighborId();
                        auto prevId = pontic->getPrevNeighborId();
                        if ( ( nextId.isValid() && movedTeeth[nextId] ) || ( prevId.isValid() && movedTeeth[prevId] ) )
                        {
                            teethIds.set( pontic->getToothID(), true );

                            auto prevNeighbour = DataModel::getTooth( jawPair, pontic->getPrevNeighborId() );
                            auto nextTooth = DataModel::getTooth( jawPair, pontic->getNextNeighborId() );
                            PonticPositioner::calculateStaging( pontic, nextTooth, prevNeighbour );
                        }
                    }
                }
            }

            else if ( event.type() == Event::Type::TeethStatusChanged )
            {
                if ( const auto eventData = reinterpret_cast<EventDataTeethStatusChanged*>( event.data() ) )
                {
                    const auto currentStageIndex = DataModel::getActiveStageIndex();
                    const auto changedIds =
                        DataModel::getChangedPresentedStatusTeethIds( jawPair, currentStageIndex, *eventData );

                    for ( auto ponticItr : pontics )
                    {
                        auto& pontic = *ponticItr;
                        auto nextId = pontic->getNextNeighborId();
                        auto prevId = pontic->getPrevNeighborId();
                        if ( ( nextId.isValid() && changedIds[nextId] ) || ( prevId.isValid() && changedIds[prevId] ) )
                        {
                            teethIds.set( pontic->getToothID(), true );
                            PonticHelpful::checkStagesVerifyNeighboursAndUpdateStaging( pontic );
                        }
                    }
                }
            }

            if ( teethIds.count() )
            {
                EventDataTeethChanged eventData{ teethIds };
                DataModel::signal()( { Event::Type::PonticsStagingChanged, &eventData } );
            }
        } );
}

void PonticUpdatePlugin::shutdown()
{
    dataConnection_.disconnect();
    historyConnection_.disconnect();
    if ( ponticSetupPlugin_ )
        ponticSetupPlugin_->shutdown();
}

MRVIEWER_PLUGIN_REGISTRATION( PonticUpdatePlugin );
