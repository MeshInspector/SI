#pragma once
#include "ISpacedButtonsWidget.h"

class DevToolsPanelWidget;
class DevToolsPanelPlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    DevToolsPanelPlugin();
    virtual ~DevToolsPanelPlugin() noexcept;

    static DevToolsPanelPlugin* instance();
private:
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;
    virtual void preDraw_() override;

    std::unique_ptr<DevToolsPanelWidget> widget_;
    boost::signals2::scoped_connection dataConnection_;
    void initWidget_();
};
