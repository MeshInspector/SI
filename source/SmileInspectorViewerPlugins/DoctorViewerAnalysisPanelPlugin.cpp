#include "DoctorViewerAnalysisPanelPlugin.h"

#include "SmileInspectorCommonPlugins/CollapsingButtonsWidget.h"
#include "SmileInspectorCommonPlugins/ISegmentedButtonsWidget.h"
#include "SmileInspectorCommonPlugins/ISpacedButtonsWidget.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/TeethColorizerPlugin.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"
#include "SmileInspectorCommonPlugins/VisibilityWidget.h"

namespace
{

DoctorViewerAnalysisPanelPlugin* sInstance{ nullptr };

// The panel wears the plate of every widget, and the two layouts differ only in how round it is - the
// same difference the two WidgetParams of the config carried, and a style apiece keeps it.
constexpr char cSpacedStyle[] = "DoctorViewerAnalysisPanelSpaced";
constexpr char cSegmentedStyle[] = "DoctorViewerAnalysisPanelSegmented";

} // namespace

// ------------------------------------------------------------------------------------------------

class DoctorViewerAnalysisPanelSpacedWidget : public ISpacedButtonsWidget
{
public:
    DoctorViewerAnalysisPanelSpacedWidget( const std::string& name, const ButtonsWidgetParams& params )
      : ISpacedButtonsWidget( name, params, nullptr, cSpacedStyle )
    {}
};

class DoctorViewerAnalysisPanelSegmentedWidget : public ISegmentedButtonsWidget
{
public:
    DoctorViewerAnalysisPanelSegmentedWidget( const std::string& name, const ButtonsWidgetParams& params )
      : ISegmentedButtonsWidget( name, params, nullptr, cSegmentedStyle )
    {}
};

// ------------------------------------------------------------------------------------------------

DoctorViewerAnalysisPanelPlugin::DoctorViewerAnalysisPanelPlugin()
{
    sInstance = this;
}

DoctorViewerAnalysisPanelPlugin::~DoctorViewerAnalysisPanelPlugin() noexcept
{
    sInstance = nullptr;
}

DoctorViewerAnalysisPanelPlugin* DoctorViewerAnalysisPanelPlugin::instance()
{
    return sInstance;
}

void DoctorViewerAnalysisPanelPlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );

    // draw before preload plugin 99, and authorization plugin 100
    MR::MultiListener<MR::PreDrawListener>::connect( viewer_, 98 );

    initWidgets_( viewer_ );

    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::ConfigParamsChanged )
            {
                reinitWidgets_();
            }
        } );
}

void DoctorViewerAnalysisPanelPlugin::initMainWidget_()
{
    const std::string widgetName = "##DoctorViewerAnalysisPanelWidget";
    const std::string& widgetType =
        MLHelpers::getConfig<std::string, "technical.DoctorViewerAnalysisPanelWidgetType">();

    const bool segmented = widgetType == "segmented";
    if ( segmented )
    {
        const auto& segmentedParams =
            MLHelpers::getConfig<ButtonsWidgetParams, "technical.DoctorViewerAnalysisPanelSegmentedWidgetParams">();
        analysisWidget_ = std::make_unique<DoctorViewerAnalysisPanelSegmentedWidget>( widgetName, segmentedParams );
    }
    else // default to "spaced"
    {
        const auto& spacedParams =
            MLHelpers::getConfig<ButtonsWidgetParams, "technical.DoctorViewerAnalysisPanelSpacedWidgetParams">();
        analysisWidget_ = std::make_unique<DoctorViewerAnalysisPanelSpacedWidget>( widgetName, spacedParams );
    }

    // --------------------------------------------------------------------------------------------

    const auto& names =
        MLHelpers::getConfig<std::vector<std::string>, "technical.DoctorViewerAnalysisPanelPluginsNames">();
    const auto& plugins = PluginsManager::getPluginsByNames( names );

    int count = 0;
    const bool mobile = ImGuiHelpers::isMobileBrowser();
    for ( const auto plugin : plugins )
    {
        if ( plugin )
        {
            // On mobile the Grid Tools / Midplane Tools collapsing menus are replaced by a single
            // inlined button; their expand widget is not created (see initSecondaryWidgets_).
            std::string itemName = plugin->name();
            if ( mobile )
            {
                // we don't allow edit mode in mobile mode
                if ( itemName == "Attachments" )
                    continue;

                if ( itemName == GridToolsPluginName )
                    itemName = "Grid";
            }
#ifdef VIEWER_ONLY
            if ( itemName == MidPlanePluginName )
                itemName = "Show Midplane";
#endif

            if ( auto it = MR::RibbonSchemaHolder::schema().items.find( itemName );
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
                else if ( std::dynamic_pointer_cast<TeethColorizerPlugin>( it->second.item ) )
                    movementColorsButtonOffsetY_ = currentOffset;

                // just a vertical placement
                const IButtonsWidget::ButtonData button{ { 0, count++ }, it->second };
                analysisWidget_->addButton( button );
            }
        }
    }
}

void DoctorViewerAnalysisPanelPlugin::initSecondaryWidgets_( MR::Viewer* viewer_ )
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

    // On mobile these collapsing menus are inlined as single buttons on the main panel
    // (see initMainWidget_), so their expand widgets are not created.
    if ( !ImGuiHelpers::isMobileBrowser() )
    {
        auto params = MLHelpers::getConfig<ButtonsWidgetParams, "technical.GridToolsWidgetParams">();
        params.positionOffset.y += gridToolsWidgetOffsetY_;
        gridToolsWidget_ = std::make_unique<GridToolsWidget>( params, analysisWidget_.get() );
        gridToolsWidget_->init( viewer_ );
    }
#ifndef VIEWER_ONLY
    {
        auto params = MLHelpers::getConfig<ButtonsWidgetParams, "technical.MidPlaneWidgetParams">();
        params.positionOffset.y += midPlaneWidgetOffsetY_;
        midPlaneWidget_ = std::make_unique<MidPlaneWidget>( params, analysisWidget_.get() );
        midPlaneWidget_->init( viewer_ );
    }
#endif
}

void DoctorViewerAnalysisPanelPlugin::initWidgets_( MR::Viewer* viewer_ )
{
    initMainWidget_(); // first !!
    analysisWidget_->makeCollapsible();

    initSecondaryWidgets_( viewer_ );
}

void DoctorViewerAnalysisPanelPlugin::reinitWidgets_()
{
    resetWidgets_();

    initWidgets_( viewer );
}

void DoctorViewerAnalysisPanelPlugin::resetWidgets_()
{
    visibilityWidget_->shutdown();
    visibilityWidget_.reset();

    // gridToolsWidget_ / midPlaneWidget_ are not created on mobile (inlined as single buttons).
    if ( gridToolsWidget_ )
    {
        gridToolsWidget_->shutdown();
        gridToolsWidget_.reset();
    }

    if ( midPlaneWidget_ )
    {
        midPlaneWidget_->shutdown();
        midPlaneWidget_.reset();
    }

    diagnosticToolsWidget_->shutdown();
    diagnosticToolsWidget_.reset();

    analysisWidget_.reset();
}

void DoctorViewerAnalysisPanelPlugin::shutdown()
{
    dataConnection_.disconnect();
    resetWidgets_();

    MR::MultiListener<MR::PreDrawListener>::disconnect();
    MR::ViewerPlugin::shutdown();
}

void DoctorViewerAnalysisPanelPlugin::preDraw_()
{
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

    if ( auto* tcp = TeethColorizerPlugin::instance();
         tcp && tcp->isActive() && analysisWidget_ && movementColorsButtonOffsetY_ >= 0.f )
    {
        if ( const auto* panelWindow = ImGui::FindWindowByName( analysisWidget_->getName().c_str() ) )
        {
            const float scale = MR::UI::scale();
            const float gap = analysisWidget_->getParams().spacing.x * scale;
            // Full window width = switcher content + ImGui window padding on
            // both sides, matching TeethColorizerViewerDialogStyle::dialogWidth().
            const float dialogWidth =
                SI::UI::jawChoiceSwitcherPreferredWidth() + 2.f * ImGui::GetStyle().WindowPadding.x;
            const ImVec2 screenPos{
                panelWindow->Pos.x - gap - dialogWidth, panelWindow->Pos.y + movementColorsButtonOffsetY_ * scale };
            tcp->setDialogWindowPos( screenPos );
        }
    }
}

MRVIEWER_PLUGIN_REGISTRATION( DoctorViewerAnalysisPanelPlugin );
