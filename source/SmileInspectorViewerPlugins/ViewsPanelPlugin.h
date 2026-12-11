#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/CollapsingButtonsInit.h"
#include "SmileInspectorCommonPlugins/IButtonsWidget.h"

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
    std::unique_ptr<SplitViewWidget> splitViewWidget_;
    boost::signals2::scoped_connection dataConnection_;
    void initViewsWidget_();
    void reloadWidgetParams_();
    ButtonsWidgetParams splitViewWidgetParams_() const;
};
