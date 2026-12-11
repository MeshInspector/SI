#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/LCSCommunication.h"

#include "MRMesh/MRSystem.h"
#include "MRViewer/MRRibbonMenu.h"

class RibbonOpenLCSPanel : public MR::RibbonMenuItem
{
public:
    RibbonOpenLCSPanel();
    virtual ~RibbonOpenLCSPanel() = default;

    virtual bool action() override;
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual bool blocking() const override { return false; }
    virtual std::string getDynamicTooltip() const override;
};

RibbonOpenLCSPanel::RibbonOpenLCSPanel() : RibbonMenuItem( "Open LCS Panel" )
{}

std::string RibbonOpenLCSPanel::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( !WebServices::LCS::isLCSRunning() )
        return s_tr( LCS_NOT_RUNNING );
    return {};
}

bool RibbonOpenLCSPanel::action()
{
    const auto url = WebServices::LCS::getLCSUrl();
    MR::OpenLink( url.c_str() );
    return true;
}

std::string RibbonOpenLCSPanel::getDynamicTooltip() const
{
    return s_tr( TOOLTIP_OPEN_LCS_PANEL );
}

MR_REGISTER_RIBBON_ITEM( RibbonOpenLCSPanel )
