#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/CollapsingButtonsInit.h"

#include "MRViewer/MRViewerPlugin.h"

class BiteJumpWidget;
class VisibilityWidget;
class IButtonsWidget;

class SmileInspectorAnalysisPanelPlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    SmileInspectorAnalysisPanelPlugin();
    virtual ~SmileInspectorAnalysisPanelPlugin() noexcept;

    static SmileInspectorAnalysisPanelPlugin* instance();
private:
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;
    virtual void preDraw_() override;

    // main widget
    std::unique_ptr<IButtonsWidget> analysisWidget_;
    void initMainWidget_();

    // secondary widgets
    std::unique_ptr<VisibilityWidget> visibilityWidget_;
    std::unique_ptr<DiagnosticToolsWidget> diagnosticToolsWidget_;
    std::unique_ptr<GridToolsWidget> gridToolsWidget_;
    std::unique_ptr<MidPlaneWidget> midPlaneWidget_;
    std::unique_ptr<BiteJumpWidget> biteJumpWidget_;

    float visibilityWidgetOffsetY_ = 0.f;
    float diagnosticToolsWidgetOffsetY_ = 0.f;
    float gridToolsWidgetOffsetY_ = 0.f;
    float midPlaneWidgetOffsetY_ = 0.f;
    float biteJumpWidgetOffsetY_ = 0.f;

    void initSecondaryWidgets_( MR::Viewer* viewer_ );

    void initWidgets_( MR::Viewer* viewer_ );
};
