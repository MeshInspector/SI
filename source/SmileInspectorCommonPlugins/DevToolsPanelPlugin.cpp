#include "DevToolsPanelPlugin.h"

#include "DeveloperModePlugin.h"
#include "PluginsManager.h"
#include "SmileInspectorPluginsUtils.h"

namespace
{

DevToolsPanelPlugin* sInstance{ nullptr };

} // namespace

// ------------------------------------------------------------------------------------------------

// no need in supporting different types of the plugin for development-purposes only
class DevToolsPanelWidget : public ISpacedButtonsWidget
{
public:
    DevToolsPanelWidget( const std::string& name, const ButtonsWidgetParams& params )
      : ISpacedButtonsWidget( name, params )
    {}
};

// ------------------------------------------------------------------------------------------------

DevToolsPanelPlugin::DevToolsPanelPlugin()
{
    sInstance = this;
}

DevToolsPanelPlugin::~DevToolsPanelPlugin() noexcept
{
    sInstance = nullptr;
}

DevToolsPanelPlugin* DevToolsPanelPlugin::instance()
{
    return sInstance;
}

void DevToolsPanelPlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );

    // draw before preload plugin 99, and authorization plugin 100
    MR::MultiListener<MR::PreDrawListener>::connect( viewer_, 98 );

    initWidget_();
    dataConnection_ = DataModel::onConfigParamsChanged( [this]() { initWidget_(); } );
}

void DevToolsPanelPlugin::initWidget_()
{
    const std::string widgetName = "##DevToolsPanelWidget";
    const auto& params = MLHelpers::getConfig<ButtonsWidgetParams, "technical.DevToolsPanelPluginParams">();
    widget_ = std::make_unique<DevToolsPanelWidget>( widgetName, params );

    // --------------------------------------------------------------------------------------------

    const auto& names = MLHelpers::getConfig<std::vector<std::string>, "technical.DevToolsPanelPluginsNames">();
    const auto plugins = PluginsManager::getPluginsByNames( names );

    int count = 0;
    for ( const auto plugin : plugins )
    {
        if ( plugin )
        {
            if ( auto it = MR::RibbonSchemaHolder::schema().items.find( plugin->name() );
                 it != MR::RibbonSchemaHolder::schema().items.end() )
            {
                // just a horizontal placement
                const IButtonsWidget::ButtonData button{ { count++, 0 }, it->second };
                widget_->addButton( button );
            }
        }
    }
}

void DevToolsPanelPlugin::shutdown()
{
    dataConnection_.disconnect();
    widget_.reset();

    MR::MultiListener<MR::PreDrawListener>::disconnect();
    MR::ViewerPlugin::shutdown();
}

void DevToolsPanelPlugin::preDraw_()
{
    if ( widget_ && DeveloperModePlugin::isDeveloperModeEnabled() )
        widget_->draw();
}

MRVIEWER_PLUGIN_REGISTRATION( DevToolsPanelPlugin );
