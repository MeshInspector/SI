#pragma once

#include "exports.h"

#include "MRViewer/MRRibbonMenuItem.h"

class FitToScreenWidget : public MR::RibbonMenuItem
{
public:
    FitToScreenWidget();
    virtual ~FitToScreenWidget();

    COREPLUGINS_API static FitToScreenWidget* instance();

    virtual bool action() override;
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
};
