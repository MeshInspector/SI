#include "ViewsPanelPlugin.h"

#include "SmileInspectorCommonPlugins/CollapsingButtonsWidget.h"
#include "SmileInspectorCommonPlugins/ISegmentedButtonsWidget.h"
#include "SmileInspectorCommonPlugins/PredefinedViewWidget.h"

namespace
{

ViewsPanelPlugin* sInstance{ nullptr };

} // namespace

// ------------------------------------------------------------------------------------------------

class ViewsButtonsGridWidget : public ISegmentedButtonsWidget
{
public:
    ViewsButtonsGridWidget( const std::string& name, const ButtonsWidgetParams& params )
      : ISegmentedButtonsWidget( name, params )
    {}
};

// ------------------------------------------------------------------------------------------------

ViewsPanelPlugin::ViewsPanelPlugin()
{
    sInstance = this;
}

ViewsPanelPlugin::~ViewsPanelPlugin() noexcept
{
    sInstance = nullptr;
}

ViewsPanelPlugin* ViewsPanelPlugin::instance()
{
    return sInstance;
}

void ViewsPanelPlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );

    // draw before preload plugin 99, and authorization plugin 100
    MR::MultiListener<MR::PreDrawListener>::connect( viewer_, 98 );

    initViewsWidget_();
    dataConnection_ = DataModel::onConfigParamsChanged( [this]() { reloadWidgetParams_(); } );
}

void ViewsPanelPlugin::reloadWidgetParams_()
{
    viewsWidget_->setParams( MLHelpers::getConfig<ButtonsWidgetParams, "technical.ViewsWidgetParams">() );
    splitViewWidget_->setParams( splitViewWidgetParams_() );
}

ButtonsWidgetParams ViewsPanelPlugin::splitViewWidgetParams_() const
{
    auto params = MLHelpers::getConfig<ButtonsWidgetParams, "technical.SplitViewWidgetParams">();
    // add offset as current height widget
    params.positionOffset.y += viewsWidget_->getHeight() - viewsWidget_->getParams().padding.y;
    return params;
}

void ViewsPanelPlugin::initViewsWidget_()
{
    const auto& viewsWidgetParams = MLHelpers::getConfig<ButtonsWidgetParams, "technical.ViewsWidgetParams">();
    viewsWidget_ = std::make_unique<ViewsButtonsGridWidget>( "##ViewsButtonsGridWidget", viewsWidgetParams );
    viewsWidget_->makeCollapsible();

    const auto& schema = MR::RibbonSchemaHolder::schema();
    auto addButtonIfExists = [&schema, this]( const MR::Vector2i& pos, const std::string& itemName )
    {
        auto it = schema.items.find( itemName );
        if ( it != schema.items.end() )
        {
            viewsWidget_->addButton( { pos, it->second } );
        }
        else
        {
            Logs::error( "ViewsPanelPlugin: Item '{}' not found in ribbon schema", itemName );
        }
    };

    addButtonIfExists( { 1, 0 }, "Upper Jaw" );
    addButtonIfExists( { 1, 1 }, "Lower Jaw" );
    addButtonIfExists(
        { 1, 2 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Front ) );
    addButtonIfExists(
        { 1, 3 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Back ) );
    addButtonIfExists(
        { 1, 4 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Right ) );
    addButtonIfExists(
        { 1, 5 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Left ) );
    addButtonIfExists(
        { 1, 6 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Bottom ) );
    addButtonIfExists(
        { 1, 7 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Top ) );
    addButtonIfExists(
        { 1, 8 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::ChinUp ) );

    {
        splitViewWidget_ = std::make_unique<SplitViewWidget>( splitViewWidgetParams_(), viewsWidget_.get() );
        splitViewWidget_->init( viewer );
    }

    addButtonIfExists( { 1, 9 }, SplitViewPluginName );
}

void ViewsPanelPlugin::shutdown()
{
    dataConnection_.disconnect();
    splitViewWidget_->shutdown();
    splitViewWidget_.reset();

    MR::MultiListener<MR::PreDrawListener>::disconnect();
    MR::ViewerPlugin::shutdown();
}

void ViewsPanelPlugin::preDraw_()
{
    if ( !viewsWidget_ )
        return;
    viewsWidget_->drawToggleTab();
    // closed panel takes split view hanging on it along
    if ( !viewsWidget_->isOpen() )
        return;
    viewsWidget_->draw();

    if ( splitViewWidget_ )
        splitViewWidget_->draw();
}

MRVIEWER_PLUGIN_REGISTRATION( ViewsPanelPlugin );
