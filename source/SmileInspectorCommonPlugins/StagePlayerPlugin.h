#pragma once
#include "exports.h"

#include "SmileBasePlugin.h"
#include "SmileInspectorPluginsUtils.h"

#include "MRViewer/MRViewerPlugin.h"

#include <atomic>

struct StagePlayerStyle;

struct StyleConfigParameters
{
    float activeStageLabelWidth = FLT_MAX;
    float activeStageLabelHeight = FLT_MAX;
    float activeStageLabelRounding = FLT_MAX;
    float activeStageLabelFontSize = FLT_MAX;
    float playButtonSize = FLT_MAX;
    float navButtonSize = FLT_MAX;
    float playButtonIconSize = FLT_MAX;
    float navButtonIconSize = FLT_MAX;
    float horizontalOffset = FLT_MAX;
    float buttonPlayCornerRadius = FLT_MAX;
    float buttonNavCornerRadius = FLT_MAX;
    int frameTimeout = INT_MAX;
    bool drawOnlyInitialAndFinalMarkInAnimation = true;
    bool activeStageLabelOnLeft = true;

    MLHELPERS_REFLECTED (
        (activeStageLabelWidth) (activeStageLabelHeight) (activeStageLabelRounding) (activeStageLabelFontSize) (playButtonSize)(navButtonSize)(playButtonIconSize)(navButtonIconSize)(horizontalOffset)(buttonPlayCornerRadius)(buttonNavCornerRadius)(frameTimeout)(drawOnlyInitialAndFinalMarkInAnimation)(activeStageLabelOnLeft) )
};

struct StageSliderStyle
{
    float stageHeight() const { return scaleScreenPoint( stageHeight_ ); }
    float stageWidth() const { return scaleScreenPoint( stageWidth_ ); }
    float upperLowerSpacing() const { return scaleScreenPoint( upperLowerSpacing_ ); }
    float stagesPadding() const { return scaleScreenPoint( stagesPadding_ ); }
    float stageRounding() const { return scaleScreenPoint( stageRounding_ ); }

    float braceThickness() const { return scaleScreenPoint( braceThickness_ ); }
    float braceUpperGap() const { return scaleScreenPoint( braceUpperGap_ ); }
    float braceWidth() const { return scaleScreenPoint( braceWidth_ ); }

    float firstStageOffset() const { return scaleScreenPoint( firstStageOffset_ ); }
    float stageTextOffset() const { return scaleScreenPoint( stageTextOffset_ ); }
    float activeAreaPadding() const { return scaleScreenPoint( activeAreaPadding_ ); }
    float stagesSpacing() const { return scaleScreenPoint( stagesSpacing_ ); }
    float grabSize() const { return scaleScreenPoint( grabSize_ ); }

    // The colours come from the StageSlider and StageSliderActiveStage styles, where a name of the
    // palette can stand for one. They are read at every call: a theme can change while we run.
    MR::Color beforeActiveStageColor() const;
    MR::Color activeStageColor() const;
    MR::Color highlightedStageRectangleColor() const;
    MR::Color activeStageRectangleColor() const;
    MR::Color markColor() const;
    MR::Color markHighlightColor() const;
    MR::Color markLabelColor() const;
    MR::Color disableBackgroundColor() const;
    MR::Color disabledMarkLabeColor() const;
    MR::Color disabledStageColor() const;
    MR::Color continuousPlayerSliderColor() const;

    float stageHeight_ = FLT_MAX;
    float stageWidth_ = FLT_MAX;
    float upperLowerSpacing_ = FLT_MAX;
    float stagesPadding_ = FLT_MAX; // padding between stages and background rectangle borders
    float stageRounding_ = FLT_MAX;

    float braceThickness_ = FLT_MAX;
    float braceUpperGap_ = FLT_MAX; // above stage marks
    float braceWidth_ = FLT_MAX;

    float firstStageOffset_ = FLT_MAX;
    float stageTextOffset_ = FLT_MAX;
    float activeAreaPadding_ = FLT_MAX;
    float stagesSpacing_ = FLT_MAX; // minimal distance between two stages
    float grabSize_ = FLT_MAX;
    bool drawOnlyInitialAndFinalMark = false;

    MLHELPERS_REFLECTED (
        (stageHeight_) (stageWidth_) (upperLowerSpacing_) (stagesPadding_) (stageRounding_)
        (braceThickness_) (braceUpperGap_) (braceWidth_)
        (firstStageOffset_) (stageTextOffset_)
        (activeAreaPadding_) (stagesSpacing_) (grabSize_) (drawOnlyInitialAndFinalMark) )
};

class StagePlayerPlugin : public SmileBasePlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    StagePlayerPlugin();
    virtual ~StagePlayerPlugin() noexcept;

    COREPLUGINS_API static StagePlayerPlugin* instance();

    COREPLUGINS_API void init( MR::Viewer* v ) override final;
    virtual void shutdown() override final;

    COREPLUGINS_API static float panelHeight();
    COREPLUGINS_API void setViewport( const MR::Box2f& viewport );

    COREPLUGINS_API void enableAnimatingMode( const bool on );
    COREPLUGINS_API bool isAnimatingMode() const;
    COREPLUGINS_API bool isPlaying() const;
    COREPLUGINS_API void startPlaying();
    COREPLUGINS_API void stopPlaying();

    COREPLUGINS_API bool isBlocked() const;

    // Reactions for shortcuts.
    // No action may happen if not conditions met.
    COREPLUGINS_API void switchToNextStep();
    COREPLUGINS_API void switchToPreviousStep();
    COREPLUGINS_API void switchToInitialStep();
    COREPLUGINS_API void switchToLastStep();
    COREPLUGINS_API void togglePlayPause();

    COREPLUGINS_API void setSwitchStageOnMouseRelease( bool doSwitchStageOnMouseRelease );

    StyleConfigParameters& params();
private:
    virtual std::string disableReason_() const override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}
    virtual void createDialogStyle_() override;
    virtual void reloadConfigParams_() override;

    virtual void preDraw_() override final;

    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}

    void drawActiveStageLabel_( ImDrawList* drawList, const ImVec2& startPos, const ImVec2& finPos );
    void drawPlayButton_( const ImVec2& startPos, const ImVec2& finPos );

    bool isSafeToSwitchState_();
    bool canSwitchToNextStep_() const;
    bool canSwitchToPreviousStep_() const;
    void switchToNextStep_();
    void switchToPreviousStep_();

    void autoplayThreadImpl_();
    void playNextStep_();

    std::shared_ptr<StagePlayerStyle> style() const;

    StageSliderStyle sliderStyle_;

    std::atomic<bool> isPlaying_ = false;
    MR::Box2f viewport_;
    Utils::Platform::TaskLoop autoPlayExecutor_;

    std::optional<std::string> editBuff_;
    bool editingStage_ = false;

    // SK: normally stages are switched while dragging mouse over stage player timeline
    // and user can observe teeth movement in real time. But in some plugins every stage change
    // leads to some complex calculation, and it is better to switch stage only on mouse release
    bool doSwitchStageOnMouseRelease_ = false;
};
