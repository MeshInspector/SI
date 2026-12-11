
#include "SummaryPlugin.h"

#include "DentalGeometry/RootMovementVolume.h"

#include "DataModelUtils/i18n.h"

#include "MRViewer/MRRibbonSchema.h"

#include <iostream>

namespace
{
SummaryPlugin* sInstance( nullptr );
}

SummaryPlugin* SummaryPlugin::instance()
{
    return sInstance;
}

SummaryPlugin::SummaryPlugin() : SmileBasePlugin( "Summary" )
{
    sInstance = this;
}

SummaryPlugin::~SummaryPlugin()
{
    sInstance = nullptr;
}

bool SummaryPlugin::onSmilePluginEnable_()
{
    Logs::info( "SummaryPlugin enable" );

    initData_();

    return StateBasePlugin::onEnable_();
}

void SummaryPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::TeethXfChanged )
            {
                if ( const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
                {
                    calculateRootVolumesMovement_( eventData->toothIds );
                }
            }
        } );
}

void SummaryPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

bool SummaryPlugin::onSmilePluginDisable_()
{
    return true;
}

void SummaryPlugin::initData_()
{
    const auto& activeJawPair = DataModel::getActiveJawPair();
    calculateRootVolumesMovement_( DataModel::getTeethIds( activeJawPair, JawType::Unknown ) );
}

void SummaryPlugin::calculateRootVolumesMovement_( const DentalBitset& ids )
{
    const auto& activeJawPair = DataModel::getActiveJawPair();
    for ( const ToothID tid : ids )
    {
        if ( const auto tooth = DataModel::getTooth( activeJawPair, tid ) )
            volumes_[tid] = calculateRootMovementVolume( *tooth );
    }
}

void SummaryPlugin::drawDialogContent_( ImGuiContext* )
{
    ImGui::Text( "%s", _tr( "Volume of root movements:" ) );
    for ( const auto& volume : volumes_ )
    {
        ImGui::Text( "%s", ( toString( volume.id() ) + ":" ).c_str() );
        ImGui::SameLine();
        std::ostringstream ostr;
        ostr << std::fixed << std::setprecision( 2 ) << *volume << " mm\u00b3";
        ImGui::Text( "%s", ostr.str().c_str() );
    }
}

MR_REGISTER_RIBBON_ITEM( SummaryPlugin )
