#include "AnatomicalBasisShowerPlugin.h"

#include "ToothDirectionsGraphics.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{

AnatomicalBasisShowerPlugin* sInstance{ nullptr };

}

AnatomicalBasisShowerPlugin::AnatomicalBasisShowerPlugin() : SmileBasePlugin( "Anatomical Basis" )
{
    sInstance = this;
}

AnatomicalBasisShowerPlugin::~AnatomicalBasisShowerPlugin()
{
    sInstance = nullptr;
}

AnatomicalBasisShowerPlugin* AnatomicalBasisShowerPlugin::instance()
{
    return sInstance;
}

bool AnatomicalBasisShowerPlugin::onSmilePluginEnable_()
{
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( DataModel::getActiveJawPair() ) )
    {
        std::shared_ptr<ToothDirectionsGraphics> dirsObj = std::make_shared<ToothDirectionsGraphics>();
        dirsObj->setXf( tooth->getBasis() ); // May be important to set Xf before adding as child due to callback that
                                             // changes parent.
        tooth->addChild( dirsObj );
    }

    return true;
}

bool AnatomicalBasisShowerPlugin::onSmilePluginDisable_()
{
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( DataModel::getActiveJawPair() ) )
    {
        for ( auto child : tooth->children() )
        {
            if ( ToothDirectionsGraphics* dirsGraphics = dynamic_cast<ToothDirectionsGraphics*>( child.get() ) )
            {
                dirsGraphics->detachFromParent();
            }
        }
    }

    return true;
}

std::string AnatomicalBasisShowerPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( const auto checkTeethExist = DataModel::checkTeethExists( jawPair ); !checkTeethExist )
        return checkTeethExist.error();

    return "";
}

MR_REGISTER_RIBBON_ITEM( AnatomicalBasisShowerPlugin )
