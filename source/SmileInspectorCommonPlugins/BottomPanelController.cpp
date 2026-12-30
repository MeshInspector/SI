#include "BottomPanelController.h"

#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "StageNavigation.h"
#include "StagePlayerPlugin.h"
#include "TeethMovementTableWidget.h"
#include "ToothChartPlugin.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"

#include "DataModelUtils/Application.h"

#include "MRViewer/ImGuiMenu.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRUITestEngine.h"

namespace
{
static BottomPanelController* sInstance = nullptr;
}

struct BottomPanelController::ButtonImpl
{
    UiState::PanelState panel;
    MR::Box2f shape;
    std::string name;
    bool hovered = false;
    bool disabled = false;
    std::string disableReason;
};

constexpr char cBottomPanelStyle[] = "BottomPanel";

struct BottomPanelStyle
{
    // Read at the moment of drawing rather than taken once: a tab is a rounded plate on the draw list,
    // and the styles of an account arrive after the panel is built.
    MR::Color normalButtonColor() const { return SI::UI::styleColor( cBottomPanelStyle, ImGuiCol_Button ); }
    MR::Color activeButtonColor() const { return SI::UI::styleColor( cBottomPanelStyle, ImGuiCol_ButtonActive ); }
    MR::Color disabledButtonColor() const { return SI::UI::styleColor( cBottomPanelStyle, ImGuiCol_FrameBg ); }
    // the caption of a tab, open or closed alike, and the little arrow beside it
    MR::Color textColor() const { return SI::UI::styleColor( cBottomPanelStyle, ImGuiCol_Text ); }
    MR::Color disabledTextColor() const { return SI::UI::styleColor( cBottomPanelStyle, ImGuiCol_TextDisabled ); }

    float arrowThickness = 1.f;
    float hoverRatio = 1.f;

    ImVec2 controlButtonSize() const
    {
        return { scaleScreenPoint( controlButtonSize_.x ), scaleScreenPoint( controlButtonSize_.y ) };
    };

    float interOffset() const { return scaleScreenPoint( interOffset_ ); };
    float cornerRadius() const { return scaleScreenPoint( cornerRadius_ ); };
    float buttonLeftOffset() const { return scaleScreenPoint( buttonLeftOffset_ ); };

    BottomPanelStyle()
    {
        controlButtonSize_ = {
            MLHelpers::getConfig<float, "technical.BottomPanelStyle.controlButtonWidth">(),
            MLHelpers::getConfig<float, "technical.BottomPanelStyle.controlButtonHeight">() };

        interOffset_ = MLHelpers::getConfig<float, "technical.BottomPanelStyle.interOffset">();
        cornerRadius_ = MLHelpers::getConfig<float, "technical.BottomPanelStyle.cornerRadius">();
        buttonLeftOffset_ = MLHelpers::getConfig<float, "technical.BottomPanelStyle.buttonLeftOffset">();

        arrowThickness = MLHelpers::getConfig<float, "technical.BottomPanelStyle.arrowThickness">();
        hoverRatio = MLHelpers::getConfig<float, "technical.BottomPanelStyle.hoverRatio">();
    }
private:
    ImVec2 controlButtonSize_ = { 0.f, 0.f };

    float interOffset_ = 0.f;
    float cornerRadius_ = 0.f;
    float buttonLeftOffset_ = 0.f;
};

BottomPanelController::BottomPanelController()
{
    sInstance = this;
    style_ = std::make_unique<BottomPanelStyle>();
    connect(
        &MR::getViewerInstance(), 9 /* to outrun compass and selection which are living at 10 group*/,
        boost::signals2::at_front );
}

BottomPanelController::~BottomPanelController()
{
    disconnect();
    dataConnection_.disconnect();
    sInstance = nullptr;
}

BottomPanelController* BottomPanelController::instance()
{
    return sInstance;
}

float BottomPanelController::getFixedPanelHeight() const
{
    // currently only StagePlayer is fixed outside viewport. Other panels are simply overlaps vieport and models.
    float panels = StagePlayerPlugin::instance()->isActive() ? StagePlayerPlugin::instance()->panelHeight() : 0.f;

    if ( appBasedState_.panelState == UiState::TeethMovement && isPanelOn_( UiState::TeethMovement ) )
        panels += TeethMovementTableWidget::instance()->desiredHeight();

    return panels;
}

void BottomPanelController::handleResize( const float sceneOffset, const float width, const float height )
{
    const auto stagePlayerPlugin = StagePlayerPlugin::instance();
    const auto movementsTableWidget = TeethMovementTableWidget::instance();
    const auto toothChartWidget = ToothChartPlugin::instance();

    float stagePlayerHeight = 0.f;
    float movementTableHeight = 0.f;
    float toothChartHeight = 0.f;

    activePanelViewport_.min = { sceneOffset, height };
    activePanelViewport_.max = { sceneOffset + width, height };

    if ( stagePlayerPlugin && stagePlayerPlugin->isActive() )
        stagePlayerHeight = stagePlayerPlugin->panelHeight();

    if ( movementsTableWidget && movementsTableWidget->isActive() )
        movementTableHeight = movementsTableWidget->desiredHeight();

    if ( toothChartWidget && toothChartWidget->isActive() )
        toothChartHeight = toothChartWidget->desiredHeight();

    // update own panels (bottom, with slider and tables)
    if ( stagePlayerPlugin )
    {
        MR::Box2f panelArea;
        panelArea.min = { sceneOffset, height - stagePlayerHeight };
        panelArea.max = { sceneOffset + width, height };

        stagePlayerPlugin->setViewport( panelArea );
        activePanelViewport_ = panelArea;
    }

    // update own panels (bottom, with slider and tables)
    if ( movementsTableWidget && movementsTableWidget->isActive() )
    {
        MR::Box2f panelArea;
        panelArea.min = { sceneOffset, height - movementTableHeight - stagePlayerHeight };
        panelArea.max = { sceneOffset + width, height - stagePlayerHeight };

        movementsTableWidget->setViewport( panelArea );
        if ( appBasedState_.panelState == UiState::TeethMovement )
            activePanelViewport_ = panelArea;
    }

    // update own panels (bottom, with slider and tables)
    if ( toothChartWidget && toothChartWidget->isActive() )
    {
        MR::Box2f panelArea;
        panelArea.min = { sceneOffset, height - toothChartHeight - stagePlayerHeight };
        panelArea.max = { sceneOffset + toothChartWidget->desiredWidth(), height - stagePlayerHeight };

        toothChartWidget->setViewport( panelArea );
        if ( appBasedState_.panelState == UiState::ToothChart )
            activePanelViewport_ = panelArea;
    }
}

void BottomPanelController::init()
{
    if ( ToothChartPlugin::instance() )
    {
        auto button = std::make_shared<ButtonImpl>();
        // _t() is a compile-time marker for xgettext; the actual translation
        // lookup happens at draw time via _tr(button.name.c_str()).
        button->name = _t( "Toothchart" );
        button->panel = UiState::ToothChart;
        button->disableReason = ToothChartPlugin::instance()->disableReason();
        button->disabled = !button->disableReason.empty();
        buttons_.push_back( button );
    }
    if ( TeethMovementTableWidget::instance() )
    {
        auto button = std::make_shared<ButtonImpl>();
        button->name = _t( "Offset table" );
        button->panel = UiState::TeethMovement;
        button->disableReason = TeethMovementTableWidget::instance()->disableReason();
        button->disabled = !button->disableReason.empty();
        buttons_.push_back( button );
    }

    userChoiceState_.panelState = UiState::None;

    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::CaseOpened )
            {
                // reset UI
                userChoiceState_.panelState = UiState::None;
                updateState_( true );
            }
        } );
}

void BottomPanelController::setState( UiState::PanelState requestedState )
{
    userChoiceState_.panelState = requestedState;
    updateState_( true );
}

void BottomPanelController::updateButtonEnablements()
{
    auto updateButtonEnablementsStates = [this]( UiState::PanelState panel, const std::string& disableReason )
    {
        for ( auto& button : buttons_ )
            if ( button->panel == panel )
            {
                button->disableReason = disableReason;
                button->disabled = !disableReason.empty();
                break;
            }
    };
    bool stateChanged = false;
    if ( const auto movementsTableWidget = TeethMovementTableWidget::instance() )
    {
        const auto disableReaon = movementsTableWidget->disableReason();
        const bool available = disableReaon.empty();

        updateButtonEnablementsStates( UiState::TeethMovement, disableReaon );
        if ( !available && appBasedState_.panelState == UiState::TeethMovement )
        {
            userChoiceState_.panelState = UiState::None;
            stateChanged = true;
        }
    }
    if ( const auto toothChartWidget = ToothChartPlugin::instance() )
    {
        const auto disableReaon = toothChartWidget->disableReason();
        const bool available = disableReaon.empty();

        updateButtonEnablementsStates( UiState::ToothChart, disableReaon );
        if ( !available && appBasedState_.panelState == UiState::ToothChart )
        {
            userChoiceState_.panelState = UiState::None;
            stateChanged = true;
        }
    }
    if ( stateChanged )
        updateState_( true );
}

void BottomPanelController::updateState_( bool force /*false*/ )
{
    UiState newState = userChoiceState_;
    // Not the user's to choose: the player is there while the case has stages to step through
    newState.stagePlayerState = StageNavigation::hasStagesToStep();

    // set new state and update UI
    if ( ( newState != appBasedState_ ) || force )
    {
        appBasedState_ = newState;

        if ( const auto stagePlayerPlugin = StagePlayerPlugin::instance() )
            stagePlayerPlugin->enable( appBasedState_.stagePlayerState );

        if ( const auto movementsTableWidget = TeethMovementTableWidget::instance() )
            movementsTableWidget->enable( appBasedState_.panelState == UiState::TeethMovement );

        if ( const auto toothChartWidget = ToothChartPlugin::instance() )
            toothChartWidget->enable( appBasedState_.panelState == UiState::ToothChart );

        if ( resizeCallback_ )
            resizeCallback_();
    }
}

bool BottomPanelController::isPanelOn_( UiState::PanelState panel ) const
{
    const MR::RibbonMenuItem* panelPlugin = nullptr;
    if ( panel == UiState::TeethMovement )
        panelPlugin = TeethMovementTableWidget::instance();
    else if ( panel == UiState::ToothChart )
        panelPlugin = ToothChartPlugin::instance();
    return panelPlugin && panelPlugin->isActive();
}

void BottomPanelController::followPanelSwitchedElsewhere_()
{
    // the panels are ribbon items too, so their own action (as disableAllPlugins calls it) goes past setState
    UiState::PanelState followedPanel = appBasedState_.panelState;
    if ( !isPanelOn_( followedPanel ) )
        followedPanel = UiState::None;
    for ( const auto panel : { UiState::TeethMovement, UiState::ToothChart } )
    {
        if ( panel != appBasedState_.panelState && isPanelOn_( panel ) )
            followedPanel = panel;
    }
    userChoiceState_.panelState = followedPanel;
}

void BottomPanelController::preDraw_()
{
    if ( !appInitialized_ && Application::isInitialized() )
    {
        appInitialized_ = true;
        updateState_( true );
    }

    // Before the early return below: with the player hidden the panel has no height and is not
    // active, so this is the only place left that can bring it back once the stages appear
    if ( appInitialized_ )
    {
        followPanelSwitchedElsewhere_();
        updateState_();
    }

    if ( !isActive() || !style_ )
        return;

    updateButtonEnablements();

    auto drawList = ImGui::GetBackgroundDrawList();

    float fontSize = ImGui::GetFontSize();

    enum ButtonState : int
    {
        None = 0,
        Normal,
        Active,
        Disabled
    };

    // Per-button width — grows with the translated label + arrow slot, but
    // never shrinks below the config default.
    //
    // Font size gotcha: renderButton() does `PushFont(font, LegacySize*0.9)`
    // for its widgets, but the drawList->AddText() call still passes the
    // *outer* `fontSize` (captured before the push). Measure with the same
    // outer size — measuring with the smaller pushed size would underestimate
    // labelWidth and text would visually crash into the arrow.
    const float textLeftPad = scaleScreenPoint( 9 );
    const float arrowGap = scaleScreenPoint( 8 );
    const float arrowGlyphWidth = scaleScreenPoint( 12 );
    const float arrowRightMargin = scaleScreenPoint( 10 );
    auto computeButtonWidth = [&]( const ButtonImpl& button ) -> float
    {
        const std::string label = s_tr( button.name.c_str() );
        const float labelW = ImGui::GetFont()->CalcTextSizeA( fontSize, FLT_MAX, 0.f, label.c_str() ).x;
        const float needed = textLeftPad + labelW + arrowGap + arrowGlyphWidth + arrowRightMargin;
        return std::max( style_->controlButtonSize().x, needed );
    };

    // positions — panel background width is the sum of dynamic per-button
    // widths + gaps between them, so a longer localized label doesn't
    // clip against the right edge of the background rect.
    float panelWidth = 0.f;
    for ( size_t i = 0; i < buttons_.size(); ++i )
    {
        panelWidth += computeButtonWidth( *buttons_[i] );
        if ( i + 1 < buttons_.size() )
            panelWidth += style_->interOffset();
    }
    ImVec2 buttonPanelBounds = { panelWidth, style_->controlButtonSize().y };
    ImVec2 buttonPanelStart = {
        activePanelViewport_.min.x + style_->buttonLeftOffset(), activePanelViewport_.min.y - buttonPanelBounds.y };

    // drawer
    auto renderButton = [&]( const ImVec2& pos, const ImVec2& size, const ButtonImpl& button, const ButtonState& state )
    {
        auto* font = ImGui::GetFont();
        ImGui::PushFont( font, font->LegacySize * 0.9f );
        MLHELPERS_FINALLY(ImGui::PopFont(););

        // background
        MR::Color buttonColor = style_->disabledButtonColor();
        // a tab that cannot be opened says so the way every other control does, by the grey of its caption
        const MR::Color textColor = button.disabled ? style_->disabledTextColor() : style_->textColor();
        if ( state == ButtonState::None )
            return;
        else if ( state == ButtonState::Active )
        {
            buttonColor = style_->activeButtonColor();
            if ( button.hovered )
                buttonColor *= style_->hoverRatio;
        }
        else if ( state == ButtonState::Normal )
        {
            buttonColor = style_->normalButtonColor();
            if ( button.hovered )
                buttonColor *= style_->hoverRatio;
        }

        drawList->AddRectFilled(
            pos, addVec( pos, size ), buttonColor.getUInt32(), style_->cornerRadius(), ImDrawFlags_RoundCornersTop );

        // caption
        ImVec2 textPos = addVec( pos, { scaleScreenPoint( 9 ), scaleScreenPoint( 9 ) } );

        // s_tr — returns std::string that we OWN, so the c_str() below lives
        // long enough for AddText and CalcTextSizeA. `_tr` returns a
        // const char* into a temporary and would dangle by the next call.
        const std::string labelText = s_tr( button.name.c_str() );
        drawList->AddText( ImGui::GetFont(), fontSize, textPos, textColor.getUInt32(), labelText.c_str() );

        // arrow — anchored to the button's right edge with a fixed margin,
        // then clamped to stay inside the button. This survives translated
        // labels (Cyrillic is wider than English) and mobile FontScaleMain
        // uplift. If a label ends up wider than the button minus the arrow
        // slot, text will visually meet the arrow — better than the arrow
        // escaping the button.
        ImVec2 arrowBound = { scaleScreenPoint( 12 ), scaleScreenPoint( 8 ) };
        const float arrowRightMargin = scaleScreenPoint( 10 );
        const float labelWidth = ImGui::GetFont()->CalcTextSizeA( fontSize, FLT_MAX, 0.f, labelText.c_str() ).x;
        const float arrowGap = scaleScreenPoint( 8 );
        const float pivotXFromText = ( textPos.x - pos.x ) + labelWidth + arrowGap + arrowBound.x / 2.f;
        const float pivotXFromRight = size.x - arrowBound.x / 2.f - arrowRightMargin;
        const float pivotX = std::min( pivotXFromText, pivotXFromRight );
        ImVec2 pivotPoint = { pivotX, scaleScreenPoint( 14 ) };
        ImVec2 arrowStart = addVec( pos, { pivotPoint.x - arrowBound.x / 2, pivotPoint.y - arrowBound.y / 2 } );
        ImVec2 arrowEnd = addVec( arrowStart, { arrowBound.x, 0 } );
        ImVec2 arrowMiddle = { ( arrowEnd.x + arrowStart.x ) / 2, arrowEnd.y + arrowBound.y };

        if ( state == ButtonState::Normal )
        {
            // reflect arrow to the down
            arrowStart.y += arrowBound.y;
            arrowEnd.y += arrowBound.y;
            arrowMiddle.y -= arrowBound.y;
        }

        if ( state == ButtonState::Active || state == ButtonState::Normal )
        {
            // do not draw arrows on inactive buttons
            drawList->AddLine( arrowStart, arrowMiddle, textColor.getUInt32(), style_->arrowThickness );
            drawList->AddLine( arrowMiddle, arrowEnd, textColor.getUInt32(), style_->arrowThickness );
        }

        // Skip the tooltip when a popup/modal is open — its manual hit-test would poke through it.
        if ( !button.disableReason.empty() && !ImGui::IsPopupOpen( "", ImGuiPopupFlags_AnyPopup ) )
        {
            ImVec2 mousePosition = ImGui::GetMousePos();
            const ImRect bb( pos, addVec( pos, size ) );
            if ( bb.Contains( mousePosition ) )
            {
                HelpersUI::WithStyle styleGuard( "DisabledTooltip" );
                ImGui::SetTooltip( "%s", button.disableReason.c_str() );
            }
        }
    };

    // draw buttons
    ImVec2 buttonPos = buttonPanelStart;
    auto drawButton = [&]( ButtonImpl& button, ImVec2& pos )
    {
        ButtonState state = ButtonState::None;
        if ( appBasedState_.panelState == button.panel )
        {
            state = ButtonState::Active;
        }
        else
        {
            if ( !button.disabled )
                state = ButtonState::Normal;
            else
                state = ButtonState::Disabled;
        }

        const float thisWidth = computeButtonWidth( button );
        const ImVec2 thisSize{ thisWidth, style_->controlButtonSize().y };

        button.shape.min = { pos.x, pos.y };
        button.shape.max = { pos.x + thisWidth, pos.y + thisSize.y };

        renderButton( addVec( pos, MR::ImGuiMV::GetMainViewportShift() ), thisSize, button, state );

        pos.x += thisWidth + style_->interOffset();
    };

    for ( const auto& button : buttons_ )
    {
        drawButton( *button, buttonPos );
    }

    exposeButtonsToTestEngine_();
}

void BottomPanelController::togglePanel_( const UiState::PanelState panel )
{
    userChoiceState_.panelState = appBasedState_.panelState == panel ? UiState::None : panel;
    updateState_();
}

void BottomPanelController::exposeButtonsToTestEngine_()
{
    // the tabs are drawn on the background and hit-tested by hand, so the test engine learns of them here
    const MR::UI::TestEngine::TreeGuard panelGroup( "BottomPanel" );
    // a click under any popup is not taken, while the test engine blocks only under a modal one
    const bool underPopup = ImGui::IsPopupOpen( "", ImGuiPopupFlags_AnyPopup );
    for ( const auto& button : buttons_ )
    {
        const std::string caption = s_tr( button->name.c_str() );
        const std::string disabledReason = underPopup ? std::string( "a popup is open" ) : button->disableReason;
        const bool pressed =
            MR::UI::TestEngine::createButton( button->name, { .disabledReason = disabledReason, .caption = caption } );
        if ( pressed && disabledReason.empty() )
            togglePanel_( button->panel );
    }
}

bool BottomPanelController::isActive() const
{
    if ( !appInitialized_ )
        return false;

    // dummy [TODO]
    return activePanelViewport_.size().x * activePanelViewport_.size().y > 1.f;
}

void BottomPanelController::setResizeCallback( std::function<void()> callback )
{
    resizeCallback_ = callback;
}

bool BottomPanelController::onMouseDown_( MR::MouseButton button, int modifier )
{
    if ( !isActive() )
        return false;

    // A popup/modal (e.g. New Case) is open on top — don't let clicks poke through to the panel.
    if ( ImGui::IsPopupOpen( "", ImGuiPopupFlags_AnyPopup ) )
        return false;

    if ( button != MR::MouseButton::Left || modifier != 0 )
        return false;

    auto mousePos = MR::getViewerInstance().mouseController().getMousePos();
    bool handled = false;
    for ( auto& control : buttons_ )
    {
        const bool buttonHandled = control->shape.contains( { (float)mousePos.x, (float)mousePos.y } );
        handled |= buttonHandled;
        if ( buttonHandled && !control->disabled )
        {
            Logs::info( "Button clicked" );
            togglePanel_( control->panel );
            break;
        }
    }
    return handled;
}

bool BottomPanelController::onMouseMove_( int mouseX, int mouseY )
{
    if ( !isActive() )
        return false;

    // Under an open popup/modal, clear hover so the panel doesn't highlight or tooltip through it.
    if ( ImGui::IsPopupOpen( "", ImGuiPopupFlags_AnyPopup ) )
    {
        for ( auto& button : buttons_ )
            button->hovered = false;
        return false;
    }

    if ( ImGui::IsMouseDown( 0 ) )
        return false;

    for ( auto& button : buttons_ )
    {
        if ( !button->disabled && button->shape.contains( { (float)mouseX, (float)mouseY } ) )
        {
            button->hovered = true;
        }
        else
            button->hovered = false;
    }
    return false;
}
