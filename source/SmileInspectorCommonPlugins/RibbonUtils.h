#pragma once
#include "exports.h"

#include "MRViewer/MRRibbonMenuItem.h"

namespace HelpersUI
{

// return caption of plugin if exists or name if caption empty
COREPLUGINS_API std::string getPluginRibbonName( const MR::RibbonMenuItem* plugin );

} // namespace HelpersUI
