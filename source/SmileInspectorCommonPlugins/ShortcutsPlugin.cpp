#include "ShortcutsPlugin.h"

#include "MRViewer/MRRibbonMenu.h"

namespace
{

ShortcutsPlugin* sInstance{ nullptr };

}

ShortcutsPlugin::ShortcutsPlugin() : RibbonMenuItem( "Shortcuts" )
{
    sInstance = this;
}

ShortcutsPlugin::~ShortcutsPlugin()
{
    sInstance = nullptr;
}

ShortcutsPlugin* ShortcutsPlugin::instance()
{
    return sInstance;
}

bool ShortcutsPlugin::action()
{
    if ( auto ribbonMenu = MR::Viewer::instance()->getMenuPluginAs<MR::RibbonMenu>() )
    {
        ribbonMenu->setShowShortcuts( !ribbonMenu->getShowShortcuts() );
    }
    return false;
}

std::string ShortcutsPlugin::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    return {};
}

bool ShortcutsPlugin::blocking() const
{
    return false;
}

MR_REGISTER_RIBBON_ITEM( ShortcutsPlugin )
