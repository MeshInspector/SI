#include "PluginsManager.h"

#include "EditModePlugin.h"

#include "SmileInspectorCommonPlugins/AlveolarDiscrepancyPlugin.h"
#include "SmileInspectorCommonPlugins/BiteClassificationPlugin.h"
#include "SmileInspectorCommonPlugins/BoltonAnalysisPlugin.h"
#include "SmileInspectorCommonPlugins/ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "SmileInspectorCommonPlugins/IPluginsManager.h"
#include "SmileInspectorCommonPlugins/OcclusogramCommonPlugin.h"
#include "SmileInspectorCommonPlugins/OverbiteOverjetPlugin.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/TeethColorizerPlugin.h"
#include "SmileInspectorCommonPlugins/VirtualBitePlugin.h"

#include "MRViewer/MRRibbonSchema.h"

namespace PluginsManager
{

class SmileInspectorViewerPluginsManager : public IPluginsManager
{
    bool checkPluginSupportAutoSaveByDisable( const SmileBasePlugin* plugin ) override
    {
        static std::vector<SmileBasePlugin*> pluginsForAutosavingOnDisable;
        if ( pluginsForAutosavingOnDisable.empty() )
        {
            pluginsForAutosavingOnDisable.push_back( EditModePlugin::instance() );
        }
        return std::find( pluginsForAutosavingOnDisable.begin(), pluginsForAutosavingOnDisable.end(), plugin ) !=
            pluginsForAutosavingOnDisable.end();
    };

    void finalizeCaseAndDo( const std::function<void()>& action ) override { action(); }

    std::string isPluginDisabled( const std::string& ) override { return {}; }

    const std::vector<PluginsRelations>& getPluginsRelations() override
    {
        static auto collectPlugins = []() -> std::vector<PluginsRelations>
        {
            std::vector<PluginsRelations> plugins;

            // diagnostic tools
            if ( const auto plugin = BoltonAnalysisPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { AlveolarDiscrepancyPlugin::instance(), BiteClassificationPlugin::instance(),
                        OverbiteOverjetPlugin::instance() } } );
            }
            if ( const auto plugin = AlveolarDiscrepancyPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { BoltonAnalysisPlugin::instance(), BiteClassificationPlugin::instance(),
                        OverbiteOverjetPlugin::instance() } } );
            }
            if ( const auto plugin = BiteClassificationPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { BoltonAnalysisPlugin::instance(), AlveolarDiscrepancyPlugin::instance(),
                        OverbiteOverjetPlugin::instance() } } );
            }
            if ( const auto plugin = OverbiteOverjetPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { BoltonAnalysisPlugin::instance(), AlveolarDiscrepancyPlugin::instance(),
                        BiteClassificationPlugin::instance() } } );
            }

            // non-blocking plugins
            if ( const auto plugin = OcclusogramCommonPlugin::instance() )
            {
                plugins.push_back( { plugin, { TeethColorizerPlugin::instance() } } );
            }
            if ( const auto plugin = TeethColorizerPlugin::instance() )
            {
                plugins.push_back( { plugin, { OcclusogramCommonPlugin::instance() } } );
            }
            return plugins;
        };
        static std::vector<PluginsRelations> plugins = collectPlugins();
        return plugins;
    }

    const std::vector<MR::RibbonMenuItem*>& getPluginsNotAllowsWhenLocked() override
    {
        static std::vector<MR::RibbonMenuItem*> plugins = {
            ExperimentalCompassPlugin::instance(),
            EditModePlugin::instance(),
        };
        return plugins;
    }

    virtual void openSetup(
        const int jawPairIndex, const std::unordered_set<const MR::RibbonMenuItem*>& excludedFromDisabled ) override
    {
        // after Edit has closed, its changes saved: Edit is not among the plugins reopened on the new setup
        const auto switchSetup = [jawPairIndex, excludedFromDisabled]()
        {
            std::vector<MR::RibbonMenuItem*> activeItems;
            for ( const auto& it : MR::RibbonSchemaHolder::schema().items )
            {
                const auto item = it.second.item.get();
                if ( item->isActive() )
                {
                    if ( excludedFromDisabled.contains( item ) )
                        continue;

                    activeItems.push_back( item );
                }
            }
            PluginsManager::disableAllPlugins(
                [jawPairIndex, activeItems]()
                {
                    MR::getViewerInstance().getGlobalHistoryStore()->clear();

                    const auto jawPairPrev = DataModel::getActiveJawPair();
                    jawPairPrev->setVisible( false );
                    const auto stageBeforeSwitch = DataModel::StageController::instance().getActive();
                    DataModel::switchJawPair( jawPairIndex );

                    PluginsManager::applyConfiguredStageAfterSetupSwitch( stageBeforeSwitch );

                    Logs::info(
                        "Setup '{}' ({}) switched to setup '{}' ({})", jawPairPrev->getRevisionName(),
                        jawPairPrev->getUid(), DataModel::getActiveJawPair()->getRevisionName(),
                        DataModel::getActiveJawPair()->getUid() );

                    for ( const auto item : activeItems )
                        PluginsManager::activatePlugin( item );
                },
                excludedFromDisabled );
        };
        // the edit is saved before the setup switches: a failed save that stays in Edit keeps this setup
        if ( const auto editMode = EditModePlugin::instance() )
            editMode->saveThenClose( switchSetup );
        else
            switchSetup();
    }
    virtual const std::unordered_set<const MR::RibbonMenuItem*>& getPluginsNotDisabledWhenChangingSetup() override
    {
        static std::unordered_set<const MR::RibbonMenuItem*> excluded = { VirtualBitePlugin::instance() };
        return excluded;
    }
    virtual const std::unordered_set<const MR::RibbonMenuItem*>& getPluginsNotDisabledWhenClosingCase() override
    {
        static std::unordered_set<const MR::RibbonMenuItem*> excluded = {};
        return excluded;
    }
};

IPluginsManager* getPluginsManagerInstance()
{
    static SmileInspectorViewerPluginsManager instance;
    return &instance;
}

} // namespace PluginsManager
