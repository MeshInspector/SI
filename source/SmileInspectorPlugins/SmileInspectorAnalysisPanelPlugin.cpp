#include "SmileInspectorAnalysisPanelPlugin.h"

#include "SmileInspectorCommonPlugins/BiteJumpSetupPlugin.h"
#include "SmileInspectorCommonPlugins/CollapsingButtonsWidget.h"
#include "SmileInspectorCommonPlugins/CommentsPlugin.h"
#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/GhostTeethPlugin.h"
#include "SmileInspectorCommonPlugins/IPLabelsPlugin.h"
#include "SmileInspectorCommonPlugins/IPRValuesPlugin.h"
#include "SmileInspectorCommonPlugins/ISpacedButtonsWidget.h"
#include "SmileInspectorCommonPlugins/MidPlanePlugin.h"
#include "SmileInspectorCommonPlugins/OcclusogramCommonPlugin.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/SceneListWidget.h"
#include "SmileInspectorCommonPlugins/StagePlayerPlugin.h"
#include "SmileInspectorCommonPlugins/TeethColorizerPlugin.h"
#include "SmileInspectorCommonPlugins/TeethNumerationLabelsPlugin.h"
#include "SmileInspectorCommonPlugins/VirtualBitePlugin.h"
#include "SmileInspectorCommonPlugins/VisibilityWidget.h"

#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonMenu.h"

namespace
{

SmileInspectorAnalysisPanelPlugin* sInstance{ nullptr };

} // namespace

// ------------------------------------------------------------------------------------------------

class SmileInspectorAnalysisPanelSpacedWidget : public ISpacedButtonsWidget
{
public:
    SmileInspectorAnalysisPanelSpacedWidget( const std::string& name, const ButtonsWidgetParams& params )
      : ISpacedButtonsWidget( name, params )
    {}
};

class SmileInspectorAnalysisPanelSegmentedWidget : public ISegmentedButtonsWidget
{
public:
    SmileInspectorAnalysisPanelSegmentedWidget( const std::string& name, const ButtonsWidgetParams& params )
      : ISegmentedButtonsWidget( name, params )
    {}
};

// ------------------------------------------------------------------------------------------------

SmileInspectorAnalysisPanelPlugin::SmileInspectorAnalysisPanelPlugin()
{
    sInstance = this;
}

SmileInspectorAnalysisPanelPlugin::~SmileInspectorAnalysisPanelPlugin() noexcept
{
    sInstance = nullptr;
}

SmileInspectorAnalysisPanelPlugin* SmileInspectorAnalysisPanelPlugin::instance()
{
    return sInstance;
}

void SmileInspectorAnalysisPanelPlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );

    // draw before preload plugin 99, and authorization plugin 100
    MR::MultiListener<MR::PreDrawListener>::connect( viewer_, 98 );

    initWidgets_( viewer_ );
}

void SmileInspectorAnalysisPanelPlugin::initMainWidget_()
{
    const std::string widgetName = "##SmileInspectorAnalysisPanelWidget";

    const std::string& widgetType =
        MLHelpers::getConfig<std::string, "technical.SmileInspectorAnalysisPanelWidgetType">();

    const bool segmented = widgetType == "segmented";
    if ( segmented )
    {
        const auto& segmentedParams =
            MLHelpers::getConfig<ButtonsWidgetParams, "technical.SmileInspectorAnalysisPanelSegmentedWidgetParams">();
        analysisWidget_ = std::make_unique<SmileInspectorAnalysisPanelSegmentedWidget>( widgetName, segmentedParams );
    }
    else // default to "spaced"
    {
        const auto& spacedParams =
            MLHelpers::getConfig<ButtonsWidgetParams, "technical.SmileInspectorAnalysisPanelSpacedWidgetParams">();
        analysisWidget_ = std::make_unique<SmileInspectorAnalysisPanelSpacedWidget>( widgetName, spacedParams );
    }

    // --------------------------------------------------------------------------------------------

    const auto& names =
        MLHelpers::getConfig<std::vector<std::string>, "technical.SmileInspectorAnalysisPanelPluginsNames">();
    const auto& plugins = PluginsManager::getPluginsByNames( names );

    int count = 0;
    for ( const auto plugin : plugins )
    {
        if ( plugin )
        {
            if ( auto it = MR::RibbonSchemaHolder::schema().items.find( plugin->name() );
                 it != MR::RibbonSchemaHolder::schema().items.end() )
            {
                float currentOffset = 0.f;
                if ( count != 0 )
                    currentOffset = segmented ? analysisWidget_->getHeight() - analysisWidget_->getParams().padding.y
                                              : analysisWidget_->getHeight() + analysisWidget_->getParams().spacing.y;

                if ( std::dynamic_pointer_cast<VisibilityWidget::OpenCloseButton>( it->second.item ) )
                    visibilityWidgetOffsetY_ = currentOffset;
                else if ( std::dynamic_pointer_cast<GridToolsWidget::OpenCloseButton>( it->second.item ) )
                    gridToolsWidgetOffsetY_ = currentOffset;
                else if ( std::dynamic_pointer_cast<DiagnosticToolsWidget::OpenCloseButton>( it->second.item ) )
                    diagnosticToolsWidgetOffsetY_ = currentOffset;
                else if ( std::dynamic_pointer_cast<MidPlaneWidget::OpenCloseButton>( it->second.item ) )
                    midPlaneWidgetOffsetY_ = currentOffset;
                else if ( std::dynamic_pointer_cast<VirtualBitePlugin>( it->second.item ) )
                    biteJumpWidgetOffsetY_ = currentOffset;

                // just a vertical placement
                const ISpacedButtonsWidget::ButtonData button{ { 0, count++ }, it->second };
                analysisWidget_->addButton( button );
            }
        }
    }
}

void SmileInspectorAnalysisPanelPlugin::initSecondaryWidgets_( MR::Viewer* viewer_ )
{
    {
        auto params = MLHelpers::getConfig<ButtonsWidgetParams, "technical.VisibilityWidgetParams">();
        params.positionOffset.y += visibilityWidgetOffsetY_;
        visibilityWidget_ = std::make_unique<VisibilityWidget>( params, analysisWidget_.get() );
        visibilityWidget_->init( viewer_ );
    }

    {
        auto params = MLHelpers::getConfig<ButtonsWidgetParams, "technical.DiagnosticToolsWidgetParams">();
        params.positionOffset.y += diagnosticToolsWidgetOffsetY_;
        diagnosticToolsWidget_ = std::make_unique<DiagnosticToolsWidget>( params, analysisWidget_.get() );
        diagnosticToolsWidget_->init( viewer_ );
    }

    {
        auto params = MLHelpers::getConfig<ButtonsWidgetParams, "technical.GridToolsWidgetParams">();
        params.positionOffset.y += gridToolsWidgetOffsetY_;
        gridToolsWidget_ = std::make_unique<GridToolsWidget>( params, analysisWidget_.get() );
        gridToolsWidget_->init( viewer_ );
    }

    {
        auto params = MLHelpers::getConfig<ButtonsWidgetParams, "technical.MidPlaneWidgetParams">();
        params.positionOffset.y += midPlaneWidgetOffsetY_;
        midPlaneWidget_ = std::make_unique<MidPlaneWidget>( params, analysisWidget_.get() );
        midPlaneWidget_->init( viewer_ );
    }

    {
        auto params = MLHelpers::getConfig<ButtonsWidgetParams, "technical.BiteJumpWidgetParams">();
        params.positionOffset.y += biteJumpWidgetOffsetY_;
        biteJumpWidget_ = std::make_unique<BiteJumpWidget>( params, analysisWidget_.get() );
        biteJumpWidget_->init( viewer_ );
    }
}

void SmileInspectorAnalysisPanelPlugin::initWidgets_( MR::Viewer* viewer_ )
{
    initMainWidget_(); // first !!
    analysisWidget_->makeCollapsible();

    initSecondaryWidgets_( viewer_ );
}

void SmileInspectorAnalysisPanelPlugin::shutdown()
{
    visibilityWidget_->shutdown();
    visibilityWidget_.reset();

    gridToolsWidget_->shutdown();
    gridToolsWidget_.reset();

    midPlaneWidget_->shutdown();
    midPlaneWidget_.reset();

    diagnosticToolsWidget_->shutdown();
    diagnosticToolsWidget_.reset();

    biteJumpWidget_->shutdown();
    biteJumpWidget_.reset();

    analysisWidget_.reset();

    MR::MultiListener<MR::PreDrawListener>::disconnect();
    MR::ViewerPlugin::shutdown();
}

void SmileInspectorAnalysisPanelPlugin::preDraw_()
{
    // EK: since the SmileInspectorPlugins project is included in the OraCAD app
    if ( !MLHelpers::getConfig<bool, "technical.DoUseSmileInspectorAnalysisPanel">() )
        return;

    if ( !analysisWidget_ )
        return;
    analysisWidget_->drawToggleTab();
    // closed panel takes widgets hanging on it along
    if ( !analysisWidget_->isOpen() )
        return;
    analysisWidget_->draw();

    if ( visibilityWidget_ )
        visibilityWidget_->draw();

    if ( gridToolsWidget_ )
        gridToolsWidget_->draw();

    if ( midPlaneWidget_ )
        midPlaneWidget_->draw();

    if ( diagnosticToolsWidget_ )
        diagnosticToolsWidget_->draw();

    if ( biteJumpWidget_ )
        biteJumpWidget_->draw();
}

MRVIEWER_PLUGIN_REGISTRATION( SmileInspectorAnalysisPanelPlugin );
