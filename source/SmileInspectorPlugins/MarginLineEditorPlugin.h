#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRVector3.h"

#include <memory>
#include <vector>

struct MarginLineEditorParams
{
    float keyPointStepMm = 2.f; // target spacing between key points along the margin line
    bool useSpline = true; // true = spline interpolation, false = geodesic
    bool highlightRoot = true; // highlight the root part of the tooth
    MR::Vector3f rootHighlightColor = { 0.85f, 0.5f, 0.2f };
    float gingivaOpacity = 0.5f; // gingiva opacity while editing (0 = invisible, 1 = opaque)
    MLHELPERS_REFLECTED(
        ( keyPointStepMm )( useSpline )( highlightRoot )( rootHighlightColor )( gingivaOpacity ) )
};

class MarginLineEditorPlugin : public SmileBasePlugin
{
public:
    MarginLineEditorPlugin();
    virtual ~MarginLineEditorPlugin();

    static MarginLineEditorPlugin* instance();

    virtual bool blocking() const override { return false; }
    virtual void drawDialog( ImGuiContext* ) override {}
private:
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;

    virtual std::string disableReason_() const override;

    virtual void connectDataOnEnable_() override {}
    virtual void disconnectDataOnDisable_() override {}
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    struct ToothEditor;
    void onContourChanged_( ToothEditor& editor, bool changed );
    void recutAndHighlight_( ToothEditor& editor );
    // Reset the fake gingiva margins of the edited teeth and notify listeners of the crown/root change
    void notifyCrownChanged_();

    // Make the gingiva semi-transparent and non-pickable so points hidden under it can be edited
    void applyGingivaTransparency_();
    void restoreGingiva_();

    struct GingivaState;

    std::vector<std::unique_ptr<ToothEditor>> editors_;
    std::vector<GingivaState> gingivaStates_;
    MarginLineEditorParams params_;
    bool active_ = false; // true only while user interaction is expected (between enable and disable)
};
