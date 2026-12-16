#include "PluginsManager.h"

#include "AppStatePlugin.h"
#include "AutosavePlugin.h"
#include "ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "FakeGingivaDeformPlugin.h"
#include "IPLabelsPlugin.h"
#include "IPluginsManager.h"
#include "OcclusogramCommonPlugin.h"
#include "RealGingivaDeformPlugin.h"
#include "RibbonExpander.h"
#include "SmileBasePlugin.h"
#include "VisibilityWidget.h"

#include "DataModelUtils/Workflow/WorkflowStepMatchTeeth.h"

#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRSceneCache.h"

namespace
{
static PluginsManager::IPluginsManager* pluginsManagerInstance = nullptr;

static std::vector<SmileBasePlugin*> allSmileBasePlugins;
static std::vector<SmileBasePlugin*> allWorkflowPlugins;

// What a matching run without its dialog turned off, to turn on again after: only what was on
std::vector<MR::RibbonMenuItem*> gPluginsHeldForMatching;
std::vector<SmileBasePlugin*> gGingivaHeldForMatching;

const PluginsManager::PluginsRelations* sGetPluginRelations( const MR::RibbonMenuItem* plugin )
{
    const auto& relations = PluginsManager::getPluginsRelations();
    const auto it = std::find_if(
        relations.begin(), relations.end(), [plugin]( const PluginsManager::PluginsRelations& pluginRelations )
        { return pluginRelations.plugin == plugin; } );
    if ( it == relations.end() )
    {
        return nullptr;
    }
    return &( *it );
}

bool sCheckIfItemIsEnemy( const MR::RibbonMenuItem* plugin, const MR::RibbonMenuItem* item )
{
    if ( const auto nonBlockingPluginRelations = sGetPluginRelations( plugin ) )
    {
        const auto& enemyPlugins = nonBlockingPluginRelations->enemyPlugins;
        const auto it = std::find_if(
            enemyPlugins.begin(), enemyPlugins.end(),
            [item]( const MR::RibbonMenuItem* enemyPlugin ) { return enemyPlugin == item; } );
        if ( it != enemyPlugins.end() )
        {
            return true;
        }
    }
    return false;
};

// What follows tooth meshes stops while matching changes them on a worker: the plugins the Matching dialog turns off
void sHoldSceneForMatching()
{
    gPluginsHeldForMatching.clear();
    for ( MR::RibbonMenuItem* const plugin : std::initializer_list<MR::RibbonMenuItem*>{
              OcclusogramCommonPlugin::instance(), IPLabelsPlugin::instance(), ExperimentalCompassPlugin::instance() } )
    {
        if ( plugin && plugin->isActive() )
        {
            plugin->action();
            gPluginsHeldForMatching.push_back( plugin );
        }
    }
    gGingivaHeldForMatching.clear();
    for ( SmileBasePlugin* const plugin : std::initializer_list<SmileBasePlugin*>{
              FakeGingivaDeformPlugin::instance(), RealGingivaDeformPlugin::instance() } )
    {
        if ( plugin && plugin->isActive() && plugin->enable( false ) )
            gGingivaHeldForMatching.push_back( plugin );
    }
    if ( const auto appState = AppStatePlugin::instance() )
        appState->stopMonitoringChanges();
}

void sReleaseSceneForMatching()
{
    for ( SmileBasePlugin* const plugin : gGingivaHeldForMatching )
        plugin->enable( true );
    gGingivaHeldForMatching.clear();
    for ( MR::RibbonMenuItem* const plugin : gPluginsHeldForMatching )
        PluginsManager::activatePlugin( plugin );
    gPluginsHeldForMatching.clear();
    if ( const auto appState = AppStatePlugin::instance() )
        appState->startMonitoringChanges();
}
} // namespace

namespace PluginsManager
{

void setPluginsManagerInstance( IPluginsManager* instance )
{
    pluginsManagerInstance = instance;
}

const std::vector<SmileBasePlugin*>& getAllSmileBasePlugins()
{
    return allSmileBasePlugins;
}
const std::vector<SmileBasePlugin*>& getAllWorkflowPlugins()
{
    return allWorkflowPlugins;
}

void registerPlugin( SmileBasePlugin* plugin )
{
    allSmileBasePlugins.push_back( plugin );
    if ( plugin->getWorkflowType() != WorkflowType::None )
        allWorkflowPlugins.push_back( plugin );
}

void registerWorkflowStepsOfPlugins()
{
    // Not from the constructor of a plugin: registersAsWorkflowStep is a virtual, and during the base
    // constructor it is the base that answers. By now every plugin is built and answers for itself
    for ( const auto plugin : allWorkflowPlugins )
    {
        if ( plugin->registersAsWorkflowStep() )
            Workflow::registerStep( plugin );
    }
    // a run of matching without its dialog stills what follows the scene, as the dialog does; here, so that every
    // application registering the steps of its plugins sets it
    if ( const auto matchTeeth =
             dynamic_cast<Workflow::MatchTeeth::Step*>( Workflow::getStep( WorkflowType::MatchTeeth ) ) )
        matchTeeth->setSceneHold( { .hold = &sHoldSceneForMatching, .release = &sReleaseSceneForMatching } );
}

bool disableAllPlugins(
    std::function<void()> callBackAfterDisable, const std::unordered_set<const MR::RibbonMenuItem*>& excludedPlugins,
    const bool forceDisableWithoutModalDialogs )
{
    // firstly try disable all plugins which can be need to run modal dialog on disable (PluginCloseWithModalDialog)
    for ( const auto tryDisablePluginWithRunDialog : { true, false } )
    {
        for ( const auto& it : MR::RibbonSchemaHolder::schema().items )
        {
            const auto item = it.second.item.get();
            if ( !item->isActive() )
                continue;

            if ( excludedPlugins.contains( item ) )
                continue;

            if ( tryDisablePluginWithRunDialog )
            {
                if ( const auto basePluginWithRunDialog = dynamic_cast<PluginCloseWithModalDialog*>( item ) )
                {
                    if ( forceDisableWithoutModalDialogs )
                    {
                        if ( !basePluginWithRunDialog->forceDisableWithoutModalDialog() )
                        {
                            Logs::error( "Plugin {} can't be disabled", item->name() );
                            return false;
                        }
                    }
                    else
                    {
                        if ( !item->action() )
                        {
                            basePluginWithRunDialog->setCallbackAfterDisable(
                                [callBackAfterDisable, excludedPlugins]()
                                { disableAllPlugins( callBackAfterDisable, excludedPlugins ); } );
                            Logs::warn( "Plugin {} can't be disabled", item->name() );
                            return false;
                        }
                    }
                }
                continue;
            }
            if ( !item->action() )
            {
                Logs::error( "Plugin {} can't be disabled", item->name() );
                return false;
            }
        }
    }
    if ( callBackAfterDisable )
        callBackAfterDisable();
    return true;
}

bool isPluginCloseDialogShown()
{
    for ( const auto& it : MR::RibbonSchemaHolder::schema().items )
    {
        const auto item = it.second.item.get();
        if ( !item->isActive() )
            continue;
        if ( const auto withDialog = dynamic_cast<PluginCloseWithModalDialog*>( item );
             withDialog && withDialog->isDialogShown() )
            return true;
    }
    return false;
}

MR::Expected<void> disableEnemyPlugins( const MR::RibbonMenuItem* plugin )
{
    if ( const auto notClosedPlugin = tryDisableEnemyPlugins( plugin ) )
        return MR::unexpected( "Can't disable enemy plugin " + notClosedPlugin->name() );
    return {};
}

std::string isNonBlockingPluginAvailable( const MR::RibbonMenuItem* plugin )
{
    if ( plugin->blocking() )
        return "";

    // if non blocking plugin is enemy for active blocking plugin we do not enable it
    for ( const auto& item : getPluginsRelations() )
    {
        if ( item.plugin->isActive() && item.plugin->blocking() )
        {
            if ( sCheckIfItemIsEnemy( item.plugin, plugin ) )
            {
                return fmt::format( "Not available when {} is active.", item.plugin->name() );
            }
            break;
        }
    }
    return "";
}

const MR::MenuItemInfo* getPluginInfoByName( const std::string& name )
{
    const auto& items = MR::RibbonSchemaHolder::schema().items;
    const auto it = items.find( name );
    return it != items.end() ? &it->second : nullptr;
}

MR::RibbonMenuItem* getPluginByName( const std::string& name )
{
    const auto info = getPluginInfoByName( name );
    return info ? info->item.get() : nullptr;
}

std::vector<MR::RibbonMenuItem*> getPluginsByNames( const std::vector<std::string>& names )
{
    std::vector<MR::RibbonMenuItem*> plugins;
    plugins.reserve( names.size() );
    for ( const auto& name : names )
    {
        if ( const auto plugin = getPluginByName( name ) )
            plugins.push_back( plugin );
    }
    return plugins;
}

bool activatePlugin( MR::RibbonMenuItem* plugin )
{
    if ( !plugin || plugin->isActive() )
        return false;

    if ( const auto basePlugin = dynamic_cast<SmileBasePlugin*>( plugin ) )
    {
        if ( !basePlugin->isAvailable() )
            return false;
    }
    else
    {
        if ( !plugin
                  ->isAvailable(
                      MR::SceneCache::getAllObjects<const MR::Object, MR::ObjectSelectivityType::Selected>() )
                  .empty() )
            return false;
    }

    if ( const auto notClosedPlugin = PluginsManager::tryDisableEnemyPlugins( plugin ) )
    {
        if ( const auto basePlugin = dynamic_cast<PluginCloseWithModalDialog*>( notClosedPlugin ) )
            basePlugin->setCallbackAfterDisable( [plugin]() { PluginsManager::activatePlugin( plugin ); } );
        return false;
    }

    const bool changed = plugin->action();
    // whatever enabled it - the ribbon, the workflow, a shortcut - the user sees in the ribbon which one is on
    if ( changed && plugin->isActive() )
        HelpersUI::revealRibbonItem( plugin->name() );
    return changed;
}

bool isPluginAllowsWhenLocked( const MR::RibbonMenuItem* plugin )
{
    if ( pluginsManagerInstance )
    {
        const auto it = std::find_if(
            pluginsManagerInstance->getPluginsNotAllowsWhenLocked().begin(),
            pluginsManagerInstance->getPluginsNotAllowsWhenLocked().end(),
            [plugin]( MR::RibbonMenuItem* pluginRelations ) { return pluginRelations == plugin; } );
        if ( it == pluginsManagerInstance->getPluginsNotAllowsWhenLocked().end() )
        {
            return true;
        }
    }
    return false;
}

void lockCase( const bool on )
{
    if ( pluginsManagerInstance )
    {
        if ( on )
        {
            for ( const auto plugin : pluginsManagerInstance->getPluginsNotAllowsWhenLocked() )
            {
                if ( plugin )
                {
                    if ( const auto statePlugin = dynamic_cast<MR::StateBasePlugin*>( plugin ) )
                        statePlugin->enable( false );
                }
            }
        }

        DataModel::Case::instance().lock( on );
    }
}

bool allowsWhenCaseLocked( const MR::RibbonMenuItem* plugin )
{
    return isPluginAllowsWhenLocked( plugin );
}

SmileBasePlugin* getWorkflowPlugin( const WorkflowType workflowType )
{
    if ( workflowType == WorkflowType::None )
        return nullptr;

    // The dialog of a step, looked up among the plugins: a step itself needs no plugin to exist
    const auto it = std::find_if(
        allWorkflowPlugins.begin(), allWorkflowPlugins.end(),
        [workflowType]( const SmileBasePlugin* plugin ) { return plugin->getWorkflowType() == workflowType; } );
    return it != allWorkflowPlugins.end() ? *it : nullptr;
}

bool checkPluginSupportAutoSaveByDisable( const SmileBasePlugin* plugin )
{
    if ( pluginsManagerInstance )
        return pluginsManagerInstance->checkPluginSupportAutoSaveByDisable( plugin );

    return false;
}

bool autoSave( const bool forceBackup )
{
    constexpr bool runDataModelCheckers = true;
    if ( const auto check = PluginsManager::checkSaveAvailable( runDataModelCheckers ); !check )
    {
        Logs::warn( "{}", check.error() );
        return false;
    }

    // run auto save
    AutosavePlugin::instance()->saveData( forceBackup );
    return true;
}

std::string isPluginDisabled( const std::string& name )
{
    if ( pluginsManagerInstance )
        return pluginsManagerInstance->isPluginDisabled( name );
    return "";
}

MR::Expected<void> checkSaveAvailable( const bool runDataModelCheckers )
{
    for ( const auto plugin : getAllSmileBasePlugins() )
    {
        if ( const auto check = plugin->checkPluginReadyForSave( runDataModelCheckers ); !check )
        {
            return check;
        }
    }
    return {};
}

void finalizeCaseAndDo( const std::function<void()>& action )
{
    if ( pluginsManagerInstance )
        pluginsManagerInstance->finalizeCaseAndDo( action );
}

const std::vector<PluginsManager::PluginsRelations>& getPluginsRelations()
{
    static const std::vector<PluginsManager::PluginsRelations> dummyList = {};
    if ( pluginsManagerInstance )
        return pluginsManagerInstance->getPluginsRelations();

    return dummyList;
}

MR::RibbonMenuItem* tryDisableEnemyPlugins( const MR::RibbonMenuItem* plugin )
{
    for ( const auto& it : MR::RibbonSchemaHolder::schema().items )
    {
        const auto item = it.second.item.get();
        if ( item == plugin || !item->isActive() )
            continue;

        if ( ( plugin->blocking() && item->blocking() ) || sCheckIfItemIsEnemy( plugin, item ) )
        {
            if ( !item->action() )
            {
                // plugin is not disabled return it
                Logs::warn( "Plugin {} can't be disabled", item->name() );
                return item;
            }
        }
    }
    return nullptr;
}

void openSetup( const int jawPairIndex )
{
    const auto pluginsNotDisabledWhenChangingSetup = getPluginsNotDisabledWhenChangingSetup();
    if ( pluginsManagerInstance )
        return pluginsManagerInstance->openSetup( jawPairIndex, pluginsNotDisabledWhenChangingSetup );
}

void applyConfiguredStageAfterSetupSwitch( DataModel::StageID stageBeforeSwitch )
{
    const auto mode = MLHelpers::getConfig<StageOnSetupSwitch, "clinical.Revisions.stageToActivateOnSetupSwitch">();
    auto& stageController = DataModel::StageController::instance();
    switch ( mode )
    {
    case StageOnSetupSwitch::KeepCurrent:
        {
            // switchJawPair() already reset active stage to initial, so restore it (clamped to new setup's count).
            const int target = std::min( stageBeforeSwitch.index, stageController.getFinal().index );
            if ( stageController.getActive().index != target )
                (void)stageController.switchTo( DataModel::StageID{ target } );
            return;
        }
    case StageOnSetupSwitch::Initial:
        if ( !stageController.isInitialActive() )
            (void)stageController.switchTo( stageController.getInitial() );
        return;
    case StageOnSetupSwitch::Final:
        // Bite jump stage of new setup, when there is one, counts as its end
        if ( !stageController.isFinalActive() || DataModel::hasBiteJumpStage( DataModel::getActiveJawPair() ) )
            (void)stageController.switchToFinal( true );
        return;
    }
}

std::unordered_set<const MR::RibbonMenuItem*> getPluginsNotDisabledWhenChangingSetup()
{
    static std::unordered_set<const MR::RibbonMenuItem*> excludedCommon;
    if ( excludedCommon.empty() )
    {
        for ( const auto& it : MR::RibbonSchemaHolder::schema().items )
        {
            if ( const auto visibilityItem = dynamic_cast<VisibilityMenuItem*>( it.second.item.get() ) )
            {
                excludedCommon.insert( visibilityItem );
            }
        }
    }

    std::unordered_set<const MR::RibbonMenuItem*> excluded = excludedCommon;
    if ( pluginsManagerInstance )
    {
        const auto& excludedSpecific = pluginsManagerInstance->getPluginsNotDisabledWhenChangingSetup();
        excluded.insert( excludedSpecific.begin(), excludedSpecific.end() );
    }
    return excluded;
}

std::unordered_set<const MR::RibbonMenuItem*> getPluginsNotDisabledWhenClosingCase()
{
    static std::unordered_set<const MR::RibbonMenuItem*> excludedCommon;
    if ( excludedCommon.empty() )
    {
        for ( const auto& it : MR::RibbonSchemaHolder::schema().items )
        {
            if ( const auto visibilityItem = dynamic_cast<VisibilityMenuItem*>( it.second.item.get() ) )
            {
                excludedCommon.insert( visibilityItem );
            }
        }
    }

    std::unordered_set<const MR::RibbonMenuItem*> excluded = excludedCommon;
    if ( pluginsManagerInstance )
    {
        const auto& excludedSpecific = pluginsManagerInstance->getPluginsNotDisabledWhenClosingCase();
        excluded.insert( excludedSpecific.begin(), excludedSpecific.end() );
    }
    return excluded;
}

} // namespace PluginsManager
