#pragma once

#ifndef EMSCRIPTEN

#include "MRViewer/MRViewerPlugin.h"

class ViewsButtonsGridWidget;
class ViewsPanelPlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    ViewsPanelPlugin();
    virtual ~ViewsPanelPlugin() noexcept;

    static ViewsPanelPlugin* instance();
private:
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;
    virtual void preDraw_() override;

    std::unique_ptr<ViewsButtonsGridWidget> viewsWidget_;
    void initViewsWidget_();
};

#endif
