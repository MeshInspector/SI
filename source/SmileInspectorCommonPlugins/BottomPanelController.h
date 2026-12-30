#pragma once
#include "exports.h"

#include "MRViewer/MRStatePlugin.h"

struct BottomPanelStyle;

class BottomPanelController
  : public MR::MultiListener<MR::PreDrawListener, MR::MouseDownListener, MR::MouseMoveListener>
{
    struct ButtonImpl;
public:
    struct UiState
    {
        enum PanelState : size_t
        {
            None = 0,
            TeethMovement,
            ToothChart
        };
        bool stagePlayerState = true;
        PanelState panelState = PanelState::None;
        bool operator==( const UiState& ref ) const = default;
        bool operator!=( const UiState& ref ) const { return !operator==( ref ); }
    };

    // lifetime
    COREPLUGINS_API BottomPanelController();
    COREPLUGINS_API virtual ~BottomPanelController();
    COREPLUGINS_API static BottomPanelController* instance();

    // dedicated init ([TODO] - move initialization to ctor?)
    COREPLUGINS_API void init();

    // Enable or disable controlled plugin stage. Need or external usage, line enable ToothChart at segmentation
    // enterence.
    COREPLUGINS_API void setState( UiState::PanelState requestedState );

    // returns space dedicated for bottom panels (eg space which should be substracted from viewport)
    COREPLUGINS_API float getFixedPanelHeight() const;

    // updates panels positions after viewer resize
    COREPLUGINS_API void handleResize( const float sceneOffset, const float width, const float height );

    // callback which is called when viewer has to be resized
    COREPLUGINS_API void setResizeCallback( std::function<void()> callback );
private:
    // overrides MR::MultiListener<MR::PreDrawListener>
    void preDraw_() override;
    bool onMouseDown_( MR::MouseButton button, int modifier ) override;
    bool onMouseMove_( int mouseX, int mouseY ) override;

    // own
    MR::Box2f activePanelViewport_;

    // panels visibility state based on user actions (eg user clicked on buttons)
    UiState userChoiceState_;
    // actual panels visibility, calculated based on application state and userChoiceState_
    UiState appBasedState_;

    std::vector<std::shared_ptr<ButtonImpl>> buttons_;
    std::function<void()> resizeCallback_;
    boost::signals2::scoped_connection dataConnection_;
    std::unique_ptr<BottomPanelStyle> style_;
    bool appInitialized_ = false;

    // invalidates appBasedState_
    void updateState_( bool force = false );
    bool isPanelOn_( UiState::PanelState panel ) const;
    void followPanelSwitchedElsewhere_();
    void togglePanel_( UiState::PanelState panel );
    void exposeButtonsToTestEngine_();
    void updateButtonEnablements();
    bool isActive() const;
};
