#pragma once

#include "ChildSegmentedButtonsWidget.h"
#include "SmileBasePlugin.h"

class ExperimentalCompassPlugin;
class VirtualBiteChanged;
struct BiteJumpSetupPluginDialogStyle;

// Computes and tunes the bite jump: mode, sliders, compass. Showing it is the Virtual Bite Jump switch,
// which this dialog stands beside; so editors of what the jump is computed on block this one alone
class BiteJumpSetupPlugin
  : public SmileListenerNoBlockingPlugin<MR::PreSetupViewListener, MR::PreDrawListener, MR::MouseMoveListener>
{
public:
    BiteJumpSetupPlugin();
    virtual ~BiteJumpSetupPlugin();

    COREPLUGINS_API static BiteJumpSetupPlugin* instance();
private:
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;

    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void drawInfoPanelContent_( ImGuiContext* ) const override;
    virtual std::string disableReason_() const override;
    virtual void viewportOnEnable_() override;
    virtual void viewportOnDisable_() override;
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    // Own edits only: dialog is not blocking, the rest of history belongs to others
    virtual void clearHistoryOnDisable_() override;
    virtual void preSetupView_() override;
    // Why compass does not take moving jaw, at the cursor
    virtual void preDraw_() override;
    virtual bool onMouseMove_( int, int ) override;
    // Jaw the jump moves is fixed while dialog is open, free in developer mode
    virtual ActiveJaw::Usage jawUsage_() const override;
    virtual std::optional<JawType> jawPreferred_() const override;

    virtual void createDialogStyle_() override;

    std::shared_ptr<BiteJumpSetupPluginDialogStyle> style();

    // Mode of present jump, or one chosen for jump to come
    DataModel::VirtualBiteMode shownMode_() const;
    void drawModeCombo_( const bool computed );
    // Why jump of active stage cannot be edited now; empty when it can
    std::string editDisableReason_() const;
    // Six sliders of jump of active stage
    void drawMovementSliders_();
    // Compass on moving jaw, in its basis; it edits jump of active stage
    void setupCompass_();
    void resetCompass_();

    std::shared_ptr<DataModel::JawPair> jawPair_;
    // Mode chosen while there is no jump yet, taken by Compute
    std::optional<DataModel::VirtualBiteMode> pendingMode_;
    bool midPlaneEnabledHere_ = false; // disabled on leaving only then

    ExperimentalCompassPlugin* compassPlugin_ = nullptr;
    int registeredCompassObject_ = -1;
    boost::signals2::scoped_connection compassConnection_;
    std::string compassTooltip_; // set by compass pick, cleared by mouse move

    // Jump before present drag of compass or slider, appended to history when it ends
    std::shared_ptr<VirtualBiteChanged> dragAction_;
};

// The Setup button of the analysis panel, drawn beside the switch while the jump is shown, as the panel
// draws the tools of Visibility and Diagnostics beside theirs
class BiteJumpWidget : public ChildSegmentedButtonsWidget
{
public:
    COREPLUGINS_API BiteJumpWidget( const ButtonsWidgetParams& params, const IButtonsWidget* parent );
    virtual ~BiteJumpWidget() = default;

    COREPLUGINS_API virtual void init( MR::Viewer* viewer_ ) override;
    COREPLUGINS_API virtual void draw() override;
};
