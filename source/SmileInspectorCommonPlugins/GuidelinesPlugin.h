#pragma once

#include "SmileBasePlugin.h"

extern const float InvalidCoord;

class GuidelinesPlugin : public SmileListenerNoBlockingPlugin<
                             MR::PreDrawListener, MR::MouseMoveListener, MR::MouseUpListener, MR::MouseDownListener>
{
public:
    GuidelinesPlugin();
    virtual ~GuidelinesPlugin();
    static GuidelinesPlugin* instance();
private:
    enum class LineType
    {
        Horizontal,
        Vertical,
        None
    };

    struct GuidelinesParams
    {
        bool dragByLine; // turns off widgets
        float dragByLineSensitivity;
        MLHELPERS_REFLECTED((dragByLine) (dragByLineSensitivity))
    } params_;

    struct GuidelinesStyle
    {
        MR::Color lineColor; // the guideline itself: a red of its own, the same in every account
        float lineWidth;
        float widgetIndentX;
        float widgetIndentY;
        float widgetRadius;
        float widgetArrowGap;
        MLHELPERS_REFLECTED((lineColor) (lineWidth)
                            (widgetIndentX) (widgetIndentY) (widgetRadius) (widgetArrowGap)
        )
    } style_;

    virtual bool onSmilePluginEnable_() override;
    virtual void preDraw_() override;
    virtual void drawDialog( ImGuiContext* ) override {}
    virtual bool onMouseMove_( int x, int y ) override;
    virtual bool onMouseUp_( MR::MouseButton btn, int modifiers ) override;
    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;

    void connectListenersOnEnable_() override;
    void disconnectListenersOnDisable_() override;

    const MR::Viewport& hoveredViewport_() const;
    LineType findUnderCursor_() const;
    void drawMoveWidgets_( ImVec2 pos, LineType type ) const;
    ImVec2 widgetPosition_( LineType type ) const;
    MR::Box2f widgetBox_( LineType type ) const;
    void setCursorByLineType_( LineType type ) const;

    float horizontalYPosNormalized_ = InvalidCoord;
    float verticalXPosNormalized_ = InvalidCoord;
    float horizontalWidgetIndentX_ = InvalidCoord; // to switch horizontal widget to visible position
    LineType moveLineType_ = LineType::None;

    bool mousePressed_ = false;
    bool postClearOtherHighlights_ = false; // clear highlights in other plugins on first preDraw after enabling
    bool clearOtherHighlightsCalled_ = false; // to do it only once, marks that it was called already
};
