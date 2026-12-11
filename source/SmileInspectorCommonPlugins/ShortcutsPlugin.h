#pragma once
#include "exports.h"

#include "MRViewer/MRRibbonMenuItem.h"

// Main purpose of this plugin (at least initial) is to add button on ribbon
class ShortcutsPlugin : public MR::RibbonMenuItem
{
public:
    ShortcutsPlugin();
    virtual ~ShortcutsPlugin();

    COREPLUGINS_API static ShortcutsPlugin* instance();
    virtual bool action() override;
private:
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual bool blocking() const override;
};
