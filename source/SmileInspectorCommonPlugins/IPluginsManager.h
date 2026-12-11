#pragma once
#include "exports.h"

#include "DataModelUtils/Workflow/WorkflowState.h"

class SmileBasePlugin;
namespace PluginsManager
{
struct PluginsRelations
{
    MR::RibbonMenuItem* plugin;
    std::vector<MR::RibbonMenuItem*> enemyPlugins; // state plugins for disabling when plugin active/enabled
};

class IPluginsManager
{
public:
    COREPLUGINS_API virtual ~IPluginsManager() = default;
    COREPLUGINS_API virtual bool checkPluginSupportAutoSaveByDisable( const SmileBasePlugin* plugin ) = 0;
    COREPLUGINS_API virtual std::string isPluginDisabled( const std::string& name ) = 0;
    COREPLUGINS_API virtual void finalizeCaseAndDo( const std::function<void()>& action ) = 0;
    COREPLUGINS_API virtual const std::vector<PluginsRelations>& getPluginsRelations() = 0;
    COREPLUGINS_API virtual const std::vector<MR::RibbonMenuItem*>& getPluginsNotAllowsWhenLocked() = 0;
    COREPLUGINS_API virtual void openSetup(
        const int jawPairIndex, const std::unordered_set<const MR::RibbonMenuItem*>& excludedFromDisabled ) = 0;
    COREPLUGINS_API virtual const std::unordered_set<const MR::RibbonMenuItem*>&
    getPluginsNotDisabledWhenChangingSetup() = 0;
    COREPLUGINS_API virtual const std::unordered_set<const MR::RibbonMenuItem*>&
    getPluginsNotDisabledWhenClosingCase() = 0;
};

} // namespace PluginsManager
