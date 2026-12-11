#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/IPluginsManager.h"

#include "DataModelUtils/Workflow/WorkflowState.h"

class SmileBasePlugin;
namespace PluginsManager
{

SMILEINSPECTORPLUGINS_API IPluginsManager* getPluginsManagerInstance();
// returns true if work action was done
SMILEINSPECTORPLUGINS_API bool runWork( SmileBasePlugin* plugin );

} // namespace PluginsManager
