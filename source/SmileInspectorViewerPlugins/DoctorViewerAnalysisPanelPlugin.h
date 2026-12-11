#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/CollapsingButtonsInit.h"

#include "MRViewer/MRViewerPlugin.h"

class VisibilityWidget;
class IButtonsWidget;

class DoctorViewerAnalysisPanelPlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    DoctorViewerAnalysisPanelPlugin();
    virtual ~DoctorViewerAnalysisPanelPlugin() noexcept;

    static DoctorViewerAnalysisPanelPlugin* instance();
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

    float visibilityWidgetOffsetY_ = 0.f;
    float diagnosticToolsWidgetOffsetY_ = 0.f;
    float gridToolsWidgetOffsetY_ = 0.f;
    float midPlaneWidgetOffsetY_ = 0.f;
    // Y offset (unscaled, in panel-local coords) of the Movement Colors
    // button. Used in preDraw_ to place TeethColorizerPlugin's compact
    // popup next to its button. -1.f = button is not on the panel.
    float movementColorsButtonOffsetY_ = -1.f;

    void initSecondaryWidgets_( MR::Viewer* viewer_ );

    void initWidgets_( MR::Viewer* viewer_ );
    void reinitWidgets_();
    void resetWidgets_();

    boost::signals2::scoped_connection dataConnection_;
};
