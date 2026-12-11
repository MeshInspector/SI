#pragma once
#include "exports.h"

#include "IPluginsManager.h"

#include "DataModelUtils/Workflow/WorkflowState.h"

#include "DataModel/StageController.h"

class SmileBasePlugin;

namespace MR
{
struct MenuItemInfo;
}

namespace PluginsManager
{

COREPLUGINS_API void registerPlugin( SmileBasePlugin* plugin );

// The plugins that are a step of the workflow themselves, put into the registry a floor below. Called once
// at startup, after Workflow::registerDefaultSteps, so that a step of its own keeps the place
COREPLUGINS_API void registerWorkflowStepsOfPlugins();
COREPLUGINS_API bool disableAllPlugins(
    const std::function<void()> callBackAfterDisable = nullptr,
    const std::unordered_set<const MR::RibbonMenuItem*>& excludedPlugins = {},
    const bool forceDisableWithoutModalDialogs = false );
// An active plugin asks the user before it closes (PluginCloseWithModalDialog): a disableAllPlugins under way waits for
// the answer. false once none asks - the plugins let go, or one stays open
COREPLUGINS_API bool isPluginCloseDialogShown();
COREPLUGINS_API MR::Expected<void> disableEnemyPlugins( const MR::RibbonMenuItem* plugin );
COREPLUGINS_API bool activatePlugin( MR::RibbonMenuItem* plugin );
// What the ribbon knows of the plugin registered under that name: its item, caption, icon and the rest;
// nullptr when the application has no such one
COREPLUGINS_API const MR::MenuItemInfo* getPluginInfoByName( const std::string& name );
// The item alone of that plugin
COREPLUGINS_API MR::RibbonMenuItem* getPluginByName( const std::string& name );
// The same for several names at once, in the order given; the names of what is not there are skipped
COREPLUGINS_API std::vector<MR::RibbonMenuItem*> getPluginsByNames( const std::vector<std::string>& names );
COREPLUGINS_API std::string isNonBlockingPluginAvailable( const MR::RibbonMenuItem* plugin );
COREPLUGINS_API bool allowsWhenCaseLocked( const MR::RibbonMenuItem* plugin );
COREPLUGINS_API void lockCase( const bool on );
COREPLUGINS_API SmileBasePlugin* getWorkflowPlugin( const WorkflowType workflowType );

COREPLUGINS_API bool checkPluginSupportAutoSaveByDisable( const SmileBasePlugin* plugin );
// return true if autosave available
COREPLUGINS_API bool autoSave( const bool forceBackup = false );
// return true if save available ( do not runDataModelCheckers when check plugin availability every frame )
COREPLUGINS_API MR::Expected<void> checkSaveAvailable( const bool runDataModelCheckers );

COREPLUGINS_API std::string isPluginDisabled( const std::string& name );

COREPLUGINS_API void setPluginsManagerInstance( IPluginsManager* instance );
COREPLUGINS_API void finalizeCaseAndDo( const std::function<void()>& action );
COREPLUGINS_API const std::vector<PluginsManager::PluginsRelations>& getPluginsRelations();
COREPLUGINS_API MR::RibbonMenuItem* tryDisableEnemyPlugins( const MR::RibbonMenuItem* plugin );
COREPLUGINS_API const std::vector<SmileBasePlugin*>& getAllWorkflowPlugins();

COREPLUGINS_API void openSetup( const int jawPairIndex );

// Stage to activate after switching setup; driven by `clinical.Revisions.stageToActivateOnSetupSwitch`.
enum class StageOnSetupSwitch
{
    KeepCurrent,
    Initial,
    Final,
};

// Applies the configured stage after switchJawPair(); `stageBeforeSwitch` must be captured before it (switchJawPair
// resets active stage).
COREPLUGINS_API void applyConfiguredStageAfterSetupSwitch( DataModel::StageID stageBeforeSwitch );

COREPLUGINS_API std::unordered_set<const MR::RibbonMenuItem*> getPluginsNotDisabledWhenClosingCase();
COREPLUGINS_API std::unordered_set<const MR::RibbonMenuItem*> getPluginsNotDisabledWhenChangingSetup();

} // namespace PluginsManager
