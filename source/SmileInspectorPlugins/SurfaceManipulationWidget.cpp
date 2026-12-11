#include "SurfaceManipulationWidget.h"

#include "Pontic/PonticPositioner.h"

#include "SmileInspectorCommonPlugins/HistoryActions.h"

#include "DataModel/Pontic.h"
#include "DataModel/Veneer.h"

#include "MRMesh/MRChangeMeshDataAction.h"
#include "MRViewer/MRAppendHistory.h"

#include <GLFW/glfw3.h>

bool SurfaceManipulationWidget::onMouseMove( int x, int y )
{
    return MR::SurfaceManipulationWidget::onMouseMove_( x, y );
}
void SurfaceManipulationWidget::clearHistory_()
{
    ponticsAction_.reset();
    if ( scopeHistory_ )
    {
        Logs::warn( "Unexpected: Guard clear history is not null" );
        if ( !scopeHistory_->combinedAction()->getStack().empty() )
        {
            Logs::error( "Unexpected: Guard clear history is not empty. We loosing history units" );
        }
        scopeHistory_->combinedAction()->getStack().clear();
        scopeHistory_.reset();
    }
}

bool SurfaceManipulationWidget::onMouseDown_( MR::Viewer::MouseButton button, int modifiers )
{
    clearHistory_();
    if ( const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( obj_ ) )
    {
        // SP check if we need to update pontics
        auto tid = tooth->getToothID();
        DentalBitset teethIds, needChangePonticsIds;
        teethIds.set( tid, true );

        auto jawPair = DataModel::getActiveJawPair();
        auto pontics = DataModel::getPontics( jawPair );

        for ( auto ponticItr : pontics )
        {
            auto& pontic = *ponticItr;
            auto nextId = pontic->getNextNeighborId();
            auto prevId = pontic->getPrevNeighborId();
            if ( ( nextId.isValid() && nextId == tid ) || ( prevId.isValid() && prevId == tid ) )
            {
                needChangePonticsIds.set( pontic->getToothID(), true );
            }
        }
        if ( needChangePonticsIds.count() )
        {
            scopeHistory_ = std::make_shared<MR::ScopeHistory>( _t( "Brush tooth and Pontic update" ) );
            if ( MR::SurfaceManipulationWidget::onMouseDown_( button, modifiers ) )
            {
                ponticsAction_ = std::make_shared<SI::HistoryActions::PonticStagesChanged>( teethIds, false );
                return true;
            }
            else
            {
                scopeHistory_.reset();
                return false;
            }
        }
    }
    // SP:: If this is not a tooth, or a tooth without neighbour pontics
    // then just call parent method
    return MR::SurfaceManipulationWidget::onMouseDown_( button, modifiers );
}

bool SurfaceManipulationWidget::onMouseUp_( MR::Viewer::MouseButton button, int modifiers )
{
    if ( MR::SurfaceManipulationWidget::onMouseUp_( button, modifiers ) )
    {
        if ( scopeHistory_ && ponticsAction_ )
        {
            if ( const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( obj_ ) )
            {
                if ( scopeHistory_->combinedAction()->getStack().empty() )
                {
                    Logs::trace( "This possible if we press mouse in Freeform mod and release it without movement" );
                    clearHistory_();
                }
                else
                {
                    for ( auto& a : scopeHistory_->combinedAction()->getStack() )
                    {
                        Logs::trace( "Scoped action: {}", a->name() );
                    }
                    MR::AppendHistory( ponticsAction_ );
                    scopeHistory_.reset();
                    ponticsAction_.reset();

                    // SP check if we need to update pontics
                    auto tid = tooth->getToothID();
                    DentalBitset teethIds, needChangePonticsIds;
                    teethIds.set( tid, true );

                    auto jawPair = DataModel::getActiveJawPair();
                    auto pontics = DataModel::getPontics( jawPair );

                    for ( auto ponticItr : pontics )
                    {
                        auto& pontic = *ponticItr;
                        auto nextId = pontic->getNextNeighborId();
                        auto prevId = pontic->getPrevNeighborId();
                        if ( ( nextId.isValid() && nextId == tid ) || ( prevId.isValid() && prevId == tid ) )
                        {
                            needChangePonticsIds.set( pontic->getToothID(), true );

                            auto prevNeighbour = DataModel::getTooth( jawPair, pontic->getPrevNeighborId() );
                            auto nextTooth = DataModel::getTooth( jawPair, pontic->getNextNeighborId() );
                            PonticPositioner::calculateStaging( pontic, nextTooth, prevNeighbour );
                        }
                    }
                    EventDataTeethChanged eventData{ needChangePonticsIds };
                    DataModel::signal()( { Event::Type::PonticsStagingChanged, &eventData } );
                }
            }
            else
            {
                Logs::warn(
                    "Unexpected: scopeHistory_ && ponticsAction_ was created but not for Tooth modified object" );
                clearHistory_();
            }
        }
        return true;
    }
    clearHistory_();
    return false;
}

void SurfaceManipulationWidget::appendMeshDataChangeHistory_( MR::ObjectMeshData&& newMeshData, const MR::FaceBitSet& )
{
    MR::AppendHistory<SI::HistoryActions::DentalMeshDataPartialChangeAndUpdateDentalDataWithBackup>(
        "mesh data", obj_, std::move( newMeshData ) );
}

bool SurfaceManipulationWidget::checkModifiers_( int modifier ) const
{
    // let alt modifier pass the plugin
    return MR::SurfaceManipulationWidget::checkModifiers_( modifier ) || modifier == GLFW_MOD_ALT;
}

void SurfaceManipulationWidget::setSettings( const Settings& settings )
{
    MR::SurfaceManipulationWidget::setSettings( settings );
    if ( obj_->asType<DataModel::Veneer>() )
        settings_.relaxForce = std::clamp( settings.relaxForce, 0.001f, 1.f );
}
