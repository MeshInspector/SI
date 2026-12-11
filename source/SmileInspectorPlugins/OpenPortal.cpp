#include "DataModelUtils/CaseManagement.h"

#include "MRMesh/MRSystem.h"
#include "MRViewer/MRRibbonMenu.h"

class RibbonOpenPortal : public MR::RibbonMenuItem
{
public:
    RibbonOpenPortal();
    virtual ~RibbonOpenPortal() = default;

    virtual bool action() override;
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual bool blocking() const override { return false; }
    virtual std::string getDynamicTooltip() const override;
};

std::string RibbonOpenPortal::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    return {};
}

RibbonOpenPortal::RibbonOpenPortal() : RibbonMenuItem( "Open Case Portal" )
{}

bool RibbonOpenPortal::action()
{
    MR::OpenLink( CaseManagement::casePortalUrl().c_str() );
    return true;
}

std::string RibbonOpenPortal::getDynamicTooltip() const
{
    return CaseManagement::casePortalTooltip();
}

MR_REGISTER_RIBBON_ITEM( RibbonOpenPortal )
