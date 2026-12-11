#include "RibbonUtils.h"

#include "PluginsManager.h"

#include "DataModelUtils/i18n.h"

#include "MRViewer/MRRibbonSchema.h"

namespace HelpersUI
{

std::string getPluginRibbonName( const MR::RibbonMenuItem* plugin )
{
    if ( !plugin )
        return {};

    std::string pluginName;
    if ( const auto info = PluginsManager::getPluginInfoByName( plugin->name() ) )
        pluginName = info->caption;
    if ( pluginName.empty() )
        pluginName = plugin->name();

    // this is the name a user reads, so it is translated here rather than at each of the places that show it
    return s_tr( pluginName );
}

} // namespace HelpersUI
