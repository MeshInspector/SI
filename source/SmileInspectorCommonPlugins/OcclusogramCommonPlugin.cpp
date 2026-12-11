#include "OcclusogramCommonPlugin.h"

#include "OcclusogramJawScansPlugin.h"
#include "OcclusogramTeethPlugin.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "MRViewer/MRRibbonSchema.h"

namespace
{

OcclusogramCommonPlugin* sInstance{ nullptr };

} // namespace

bool OcclusogramCommonPlugin::isModeOcclusogramTeeth()
{
    if ( DataModel::hasTeeth( DataModel::getActiveJawPair(), JawType::Upper ) &&
         DataModel::hasTeeth( DataModel::getActiveJawPair(), JawType::Lower ) )
        return true;

    return false;
}

OcclusogramCommonPlugin::OcclusogramCommonPlugin() : SmileBasePlugin( "Occlusogram" )
{
    sInstance = this;
}

OcclusogramCommonPlugin::~OcclusogramCommonPlugin()
{
    sInstance = {};
}

OcclusogramCommonPlugin* OcclusogramCommonPlugin::instance()
{
    return sInstance;
}

std::string OcclusogramCommonPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkScansFacialOcclusalAdjusted = DataModel::checkScansFacialOcclusalAdjusted();
         !checkScansFacialOcclusalAdjusted )
        return checkScansFacialOcclusalAdjusted.error();

    if ( isModeOcclusogramTeeth() )
        return OcclusogramTeethPlugin::instance()->disableReason();

    return OcclusogramJawScansPlugin::instance()->disableReason();
}

bool OcclusogramCommonPlugin::onSmilePluginEnable_()
{
    if ( isModeOcclusogramTeeth() )
    {
        OcclusogramJawScansPlugin::instance()->enable( false );
        return OcclusogramTeethPlugin::instance()->enable( true );
    }
    else
    {
        OcclusogramTeethPlugin::instance()->enable( false );
        return OcclusogramJawScansPlugin::instance()->enable( true );
    }
}

bool OcclusogramCommonPlugin::onSmilePluginDisable_()
{
    const bool disableOcclusogramTeethPlugin = OcclusogramTeethPlugin::instance()->enable( false );
    const bool disableOcclusogramJawScansPlugin = OcclusogramJawScansPlugin::instance()->enable( false );

    return disableOcclusogramTeethPlugin || disableOcclusogramJawScansPlugin;
}

const HeatMap::Mode OcclusogramCommonPlugin::getMode() const
{
    if ( isModeOcclusogramTeeth() )
        return OcclusogramTeethPlugin::instance()->getMode();
    return OcclusogramJawScansPlugin::instance()->getMode();
}

void OcclusogramCommonPlugin::setMode( const HeatMap::Mode mode )
{
    OcclusogramTeethPlugin::instance()->setMode( mode );
    OcclusogramJawScansPlugin::instance()->setMode( mode );
}

MR_REGISTER_RIBBON_ITEM( OcclusogramCommonPlugin )
