#include "PluginsManager.h"

#include "AlignIOScansToCBCTPlugin.h"
#include "ArticulationPlugin.h"
#include "CloseCasePlugin.h"
#include "CompassPlugin.h"
#include "CTBonesExtractionPlugin.h"
#include "CustomMRVolumeRenderingPlugin.h"
#include "ExportLazyPlugin.h"
#include "FinalPosPlugin.h"
#include "LibraryEditorPlugin.h"
#include "LoadCBCTFolderPlugin.h"
#include "ManualFillersPlugin.h"
#include "MarginLineEditorPlugin.h"
#include "MatchTeethPlugin.h"
#include "MoveObjectByCursorPlugin.h"
#include "NewCasePlugin.h"
#include "Nightguards/NightguardsExportPlugin.h"
#include "Nightguards/NightguardsGeneratorPlugin.h"
#include "OcclusalFacialSetupPlugin.h"
#include "Pontic/PonticSetupPlugin.h"
#include "PresetupScansPlugin.h"
#include "RenumberPlugin.h"
#include "SaveCasePlugin.h"
#include "SculptingPlugin.h"
#include "SectionPlugin.h"
#include "SegmentationPlugin.h"
#include "SelectPrimitivesPlugin.h"
#include "StagingPlugin.h"
#include "StagingWidget.h"

#include "SmileInspectorCommonPlugins/AlveolarDiscrepancyPlugin.h"
#include "SmileInspectorCommonPlugins/AutosavePlugin.h"
#include "SmileInspectorCommonPlugins/BiteClassificationPlugin.h"
#include "SmileInspectorCommonPlugins/BiteJumpSetupPlugin.h"
#include "SmileInspectorCommonPlugins/BoltonAnalysisPlugin.h"
#include "SmileInspectorCommonPlugins/ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "SmileInspectorCommonPlugins/GhostTeethPlugin.h"
#include "SmileInspectorCommonPlugins/IPLabelsPlugin.h"
#include "SmileInspectorCommonPlugins/IPRValuesPlugin.h"
#include "SmileInspectorCommonPlugins/MidPlaneAxesPlugin.h"
#include "SmileInspectorCommonPlugins/MidPlanePlugin.h"
#include "SmileInspectorCommonPlugins/OcclusogramCommonPlugin.h"
#include "SmileInspectorCommonPlugins/OpenCasePlugin.h"
#include "SmileInspectorCommonPlugins/OverbiteOverjetPlugin.h"
#include "SmileInspectorCommonPlugins/PlaceAttachmentsPlugin.h"
#include "SmileInspectorCommonPlugins/PluginCloseWithModalDialog.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/RevisionsPlugin.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"
#include "SmileInspectorCommonPlugins/TeethColorizerPlugin.h"
#include "SmileInspectorCommonPlugins/TeethMovementTableWidget.h"
#include "SmileInspectorCommonPlugins/TeethNumerationLabelsPlugin.h"
#include "SmileInspectorCommonPlugins/ToothChartPlugin.h"
#include "SmileInspectorCommonPlugins/VirtualBitePlugin.h"

#include "DataModelUtils/i18n.h"

#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRSceneCache.h"

namespace
{} // namespace

namespace PluginsManager
{

bool runWork( SmileBasePlugin* plugin )
{
    if ( !plugin )
    {
        return false;
    }
    if ( plugin->isActive() )
    {
        const auto work = plugin->hasWork( DataModel::getActiveJawPair() );
        if ( work.hasWork && work.callback )
        {
            work.callback();
            return true;
        }
    }
    else
    {
        activatePlugin( plugin );
    }
    return false;
}

class SmileInspectorPluginsManager : public IPluginsManager
{
    bool checkPluginSupportAutoSaveByDisable( const SmileBasePlugin* plugin ) override
    {
        static std::vector<SmileBasePlugin*> pluginsForAutosavingOnDisable;
        if ( pluginsForAutosavingOnDisable.empty() )
        {
            // insert all workflow plugins
            pluginsForAutosavingOnDisable.insert(
                pluginsForAutosavingOnDisable.end(), getAllWorkflowPlugins().begin(), getAllWorkflowPlugins().end() );
            pluginsForAutosavingOnDisable.push_back( SculptingPlugin::instance() );
            pluginsForAutosavingOnDisable.push_back( SelectPrimitivesPlugin::instance() );
        }
        return std::find( pluginsForAutosavingOnDisable.begin(), pluginsForAutosavingOnDisable.end(), plugin ) !=
            pluginsForAutosavingOnDisable.end();
    };

    void finalizeCaseAndDo( const std::function<void()>& action ) override
    {
        const auto pluginCloseCase = MR::Viewer::instanceRef().getPluginInstance<CloseCasePlugin>();
        if ( pluginCloseCase && DataModel::isCaseOpened() )
        {
            Logs::info( "Close case before sign out" );
            pluginCloseCase->closeCase( [action]() { action(); } );
        }
        else
            action();
    }

    std::string isPluginDisabled( const std::string& name ) override
    {
        if ( name == RevisionsPlugin::instance()->name() )
        {
            if ( const auto plugin = ExportLazyPlugin::instance() )
            {
                if ( plugin->isActive() )
                    return s_tr( "Export is in progress." );
            }

            return {};
        }
        if ( name == "PredefinedViewPresetMenuItem" )
        {
            if ( const auto ofsPlugin = OcclusalFacialSetupPlugin::instance() )
                if ( const auto preciseModeError = ofsPlugin->disableEnemiesPreciseMode(); !preciseModeError.empty() )
                    return preciseModeError;
            return {};
        }

        return {};
    }

    const std::vector<PluginsRelations>& getPluginsRelations() override
    {
        static auto collectPlugins = []() -> std::vector<PluginsRelations>
        {
            std::vector<PluginsRelations> plugins;

            MR::RibbonMenuItem* const cbctScanVisivilityButton = PluginsManager::getPluginByName( "CBCT Scan" );

            // blocking plugins
            if ( const auto plugin = RibbonNewCasePlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { SculptingPlugin::instance(), ToothChartPlugin::instance(), OcclusogramCommonPlugin::instance(),
                        IPLabelsPlugin::instance(), TeethNumerationLabelsPlugin::instance() } } );
            }
            if ( const auto plugin = RibbonOpenCasePlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { SculptingPlugin::instance(), ToothChartPlugin::instance(), OcclusogramCommonPlugin::instance(),
                        IPLabelsPlugin::instance(), TeethNumerationLabelsPlugin::instance() } } );
            }
            if ( const auto plugin = RibbonLoadCBCTFolderPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { SculptingPlugin::instance(), ToothChartPlugin::instance(), OcclusogramCommonPlugin::instance(),
                        IPLabelsPlugin::instance(), TeethNumerationLabelsPlugin::instance() } } );
            }
            if ( const auto plugin = OcclusalFacialSetupPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { ToothChartPlugin::instance(), OcclusogramCommonPlugin::instance(), IPLabelsPlugin::instance(),
                        TeethNumerationLabelsPlugin::instance(), PlaceAttachmentsPlugin::instance(),
                        ExperimentalCompassPlugin::instance(), PresetupScansPlugin::instance(),
                        GhostTeethPlugin::instance(), MarginLineEditorPlugin::instance(), VirtualBitePlugin::instance(),
                        BiteJumpSetupPlugin::instance(), cbctScanVisivilityButton } } );
            }
            if ( const auto plugin = GhostTeethPlugin::instance() )
            {
                plugins.push_back( { plugin, { OcclusalFacialSetupPlugin::instance() } } );
            }
            if ( const auto plugin = ArticulationPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { ToothChartPlugin::instance(), PlaceAttachmentsPlugin::instance(), cbctScanVisivilityButton,
                        VirtualBitePlugin::instance(), BiteJumpSetupPlugin::instance(),
                        MarginLineEditorPlugin::instance() } } );
            }
            if ( const auto plugin = SegmentationPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { OcclusogramCommonPlugin::instance(), IPLabelsPlugin::instance(),
                        TeethNumerationLabelsPlugin::instance(), PlaceAttachmentsPlugin::instance(),
                        MarginLineEditorPlugin::instance(), VirtualBitePlugin::instance(),
                        BiteJumpSetupPlugin::instance(), cbctScanVisivilityButton } } );
            }

            if ( const auto plugin = MatchTeethPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { IPRValuesPlugin::instance(), PlaceAttachmentsPlugin::instance(),
                        ObjectSection::SectionPlugin::instance(), MarginLineEditorPlugin::instance(),
                        VirtualBitePlugin::instance(), BiteJumpSetupPlugin::instance() } } );
            }
            // resolved by name to avoid including AttachCTRootsPlugin.h (its CBCT namespace clashes with
            // NewCasePlugin.h)
            if ( const auto plugin = PluginsManager::getPluginByName( "Attach CT Roots" ) )
            {
                plugins.push_back( { plugin, { MarginLineEditorPlugin::instance() } } );
            }

            if ( const auto plugin = ExportLazyPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { PlaceAttachmentsPlugin::instance(), OcclusogramCommonPlugin::instance(),
                        IPLabelsPlugin::instance(), IPRValuesPlugin::instance(), PonticSetupPlugin::instance(),
                        MarginLineEditorPlugin::instance(), BiteJumpSetupPlugin::instance() } } );
            }
            if ( const auto plugin = FinalPosPlugin::instance() )
            {
                // StagingWidget is owned by the blocking StagingPlugin, listing it here tears it down on its own.
                // The jump itself stays shown: the bite is what the final position is judged by
                plugins.push_back(
                    { plugin, { MarginLineEditorPlugin::instance(), BiteJumpSetupPlugin::instance() } } );
            }
            if ( const auto plugin = StagingPlugin::instance() )
            {
                plugins.push_back( { plugin, { BiteJumpSetupPlugin::instance() } } );
            }
            if ( const auto plugin = PonticSetupPlugin::instance() )
            {
                // Moving pontic edits final position the bite jump is computed on, so it is not tuned meanwhile
                plugins.push_back( { plugin, { BiteJumpSetupPlugin::instance() } } );
            }
            if ( const auto plugin = BiteJumpSetupPlugin::instance() )
            {
                plugins.push_back( { plugin, { PonticSetupPlugin::instance() } } );
            }
            if ( const auto plugin = AlignIOScansToCBCTPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      {
                          ExperimentalCompassPlugin::instance(),
                          PresetupScansPlugin::instance(),
                      } } );
            }
            if ( const auto plugin = CTBonesExtractionPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      {
                          ExperimentalCompassPlugin::instance(),
                          PresetupScansPlugin::instance(),
                      } } );
            }
            if ( const auto plugin = RenumberPlugin::instance() )
            {
                std::vector<MR::RibbonMenuItem*> enemies;
                for ( const auto workflowPlugin : PluginsManager::getAllWorkflowPlugins() )
                    enemies.push_back( workflowPlugin );
                enemies.push_back( BoltonAnalysisPlugin::instance() );
                enemies.push_back( IPRValuesPlugin::instance() );
                enemies.push_back( OverbiteOverjetPlugin::instance() );
                plugins.push_back( { plugin, std::move( enemies ) } );
            }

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
            if ( const auto plugin = StagingWidget::instance() )
            {
                plugins.push_back( { plugin, { FinalPosPlugin::instance() } } );
            }
            if ( const auto plugin = CompassPlugin::instance() )
            {
                plugins.push_back(
                    { plugin, { MoveObjectByCursorPlugin::instance(), ExperimentalCompassPlugin::instance() } } );
            }
            if ( const auto plugin = MoveObjectByCursorPlugin::instance() )
            {
                plugins.push_back( { plugin, { CompassPlugin::instance(), ExperimentalCompassPlugin::instance() } } );
            }
            if ( const auto plugin = ExperimentalCompassPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { MoveObjectByCursorPlugin::instance(), CompassPlugin::instance(),
                        SculptingPlugin::instance() } } );
            }
            if ( const auto plugin = PlaceAttachmentsPlugin::instance() )
            {
                plugins.push_back( { plugin, { SculptingPlugin::instance(), SelectPrimitivesPlugin::instance() } } );
            }
            if ( const auto plugin = SculptingPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { PlaceAttachmentsPlugin::instance(), SelectPrimitivesPlugin::instance(),
                        ExperimentalCompassPlugin::instance() } } );
            }
            if ( const auto plugin = SelectPrimitivesPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { PlaceAttachmentsPlugin::instance(), SculptingPlugin::instance(),
                        NightguardsGeneratorPlugin::instance(), NightguardsExportPlugin::instance() } } );
            }
            if ( const auto plugin = NightguardsGeneratorPlugin::instance() )
            {
                plugins.push_back( { plugin, { SelectPrimitivesPlugin::instance() } } );
            }
            if ( const auto plugin = NightguardsExportPlugin::instance() )
            {
                plugins.push_back( { plugin, { SelectPrimitivesPlugin::instance(), PonticSetupPlugin::instance() } } );
            }
            if ( const auto plugin = LibraryEditorPlugin::instance() )
            {
                plugins.push_back(
                    { plugin,
                      { TeethMovementTableWidget::instance(), OcclusalFacialSetupPlugin::instance(),
                        FinalPosPlugin::instance(), StagingPlugin::instance(), SegmentationPlugin::instance(),
                        MatchTeethPlugin::instance(), VirtualBitePlugin::instance(),
                        BiteJumpSetupPlugin::instance() } } );
            }
            if ( const auto plugin = OcclusogramCommonPlugin::instance() )
            {
                plugins.push_back( { plugin, { TeethColorizerPlugin::instance() } } );
            }
            if ( const auto plugin = TeethColorizerPlugin::instance() )
            {
                plugins.push_back( { plugin, { OcclusogramCommonPlugin::instance() } } );
            }
            if ( const auto plugin = CustomMRVolumeRenderingPlugin::instance() )
            {
                plugins.push_back( { plugin, { MidPlanePlugin::instance(), MidPlaneAxesPlugin::instance() } } );
            }

            // Scan Deviation holds the stages on stage 0, where it measures, and blocks the controller: an enemy both
            // ways of every plugin that switches the stages or blocks them itself. By name, as it has no instance.
            // Occlusogram too: both colour the same scans and teeth, each restoring what it kept, and legends overlap
            if ( const auto scanDeviation = PluginsManager::getPluginByName( "Scan Deviation" ) )
            {
                const std::vector<MR::RibbonMenuItem*> enemies = {
                    OcclusogramCommonPlugin::instance(), FinalPosPlugin::instance(),
                    StagingPlugin::instance(),           StagingWidget::instance(),
                    MatchTeethPlugin::instance(),        PluginsManager::getPluginByName( "Real Gingiva Create" ),
                    ManualFillersPlugin::instance(),     ExportLazyPlugin::instance(),
                    PlaceAttachmentsPlugin::instance(),  OcclusalFacialSetupPlugin::instance(),
                    SegmentationPlugin::instance() };
                plugins.push_back( { scanDeviation, enemies } );
                for ( const auto enemy : enemies )
                {
                    if ( !enemy )
                        continue;
                    // the first relation of a plugin is the one looked up: Scan Deviation joins it, or makes one
                    const auto own = std::find_if(
                        plugins.begin(), plugins.end(),
                        [enemy]( const PluginsRelations& relations ) { return relations.plugin == enemy; } );
                    if ( own != plugins.end() )
                        own->enemyPlugins.push_back( scanDeviation );
                    else
                        plugins.push_back( { enemy, { scanDeviation } } );
                }
            }
            return plugins;
        };
        static std::vector<PluginsRelations> plugins = collectPlugins();
        return plugins;
    }

    const std::vector<MR::RibbonMenuItem*>& getPluginsNotAllowsWhenLocked() override
    {
        static std::vector<MR::RibbonMenuItem*> plugins = {
            SaveMenuItem::instance(),       OcclusalFacialSetupPlugin::instance(), ArticulationPlugin::instance(),
            SegmentationPlugin::instance(), MatchTeethPlugin::instance(),          SculptingPlugin::instance(),
            CompassPlugin::instance(),      MoveObjectByCursorPlugin::instance() };
        return plugins;
    }

    virtual void openSetup(
        const int jawPairIndex, const std::unordered_set<const MR::RibbonMenuItem*>& excludedFromDisabled ) override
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
    }

    virtual const std::unordered_set<const MR::RibbonMenuItem*>& getPluginsNotDisabledWhenChangingSetup() override
    {
        // Bite jump dialog is closed and opened again on new setup, as other plugins
        static std::unordered_set<const MR::RibbonMenuItem*> excluded = {};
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
    static SmileInspectorPluginsManager instance;
    return &instance;
}

} // namespace PluginsManager
