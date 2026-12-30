#include "StagePlayerPlugin.h"

#include "AnimationPlugin.h"
#include "MechanicalArticulator/VirtualBiteController.h"
#include "StageNavigation.h"
#include "UIStyleManager.h"
#include "UIUtils.h"

#include "DataModel/ToothStagesUtils.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonFontManager.h"
#include "MRViewer/MRUITestEngine.h"

// #pragma optimize( "", off )

namespace
{

constexpr char cJumpBackIcon[] = "player_jump_back.svg";
constexpr char cStepBackIcon[] = "player_step_back.svg";
constexpr char cStepForwardIcon[] = "player_step_forward.svg";
constexpr char cJumpForwardIcon[] = "player_jump_forward.svg";
constexpr char cPlayIcon[] = "player_play.svg";
constexpr char cPauseIcon[] = "player_pause.svg";

StagePlayerPlugin* sInstance{ nullptr };

const char* STAGE_PLAYER_IMGUI_NAME = "Stages##PlayerPlugin";

// A button of the player: the icon painted in the text colour pushed for it, as the png icons were tinted, so that a
// disabled button and the inverted stop one keep their colours
bool sPlayerButton(
    const char* icon, const MR::Vector2f& iconSize, const char* buttonLabel, const MR::Vector2f& buttonSize )
{
    const ImVec4 textColor = ImGui::GetStyleColorVec4( ImGuiCol_Text );
    return ImGuiHelpers::buttonIconicSvg(
        icon, iconSize, buttonLabel, buttonSize,
        ImGuiHelpers::ButtonIconicSvgParams{
            .iconColor = MR::Color( textColor.x, textColor.y, textColor.z, textColor.w ) } );
}

// This code was taken from ImGUI internals and reworked to meet out requirements
float OwnScaleRatioFromValue( float v, float v_min, float v_max )
{
    if ( v_min == v_max )
        return 0.0f;

    const float v_clamped = ( v_min < v_max ) ? ImClamp( v, v_min, v_max ) : ImClamp( v, v_max, v_min );

    // Linear slider
    return ( v_clamped - v_min ) / ( v_max - v_min );
}

float OwnScaleValueFromRatio( float t, float v_min, float v_max )
{
    if ( t <= 0.0f || v_min == v_max )
        return v_min;
    if ( t >= 1.0f )
        return v_max;

    float result = 0.f;

    // Linear slider
    if ( t < 1.0 )
    {
        result = v_min + ( v_max - v_min ) * t;
    }

    return result;
}

int sFilterDigitsOnly( ImGuiInputTextCallbackData* data )
{
    if ( data->EventChar >= '0' && data->EventChar <= '9' )
        return 0;
    return 1;
}

bool sIsStringBlank( const std::string& s )
{
    return std::all_of( s.begin(), s.end(), []( unsigned char c ) { return c == '\0' || std::isspace( c ); } );
};

template <typename T>
bool StageSliderBehavior(
    const ImRect& bb, ImGuiID id, T* value, const T v_min, const T v_max, ImGuiSliderFlags flags,
    ImRect* outActiveStageBB, const StageSliderStyle& sliderStyle )
{
    ImGuiContext& g = *GImGui;

    const ImGuiAxis axis = ImGuiAxis_X;

    // Calculate bounds
    const float grabPadding = 0.0f; // maybe usefull in future to shrink/expand grab

    const float sliderSize = ( bb.Max[axis] - bb.Min[axis] ) - grabPadding * 2.0f - sliderStyle.activeAreaPadding() * 2;
    float grabSize = sliderStyle.grabSize();
    grabSize = ImMin( grabSize, sliderSize );
    const float sliderUsableSize = sliderSize - grabSize;
    const float sliderUsablePositionMin =
        bb.Min[axis] + grabPadding + grabSize * 0.5f + sliderStyle.activeAreaPadding();
    const float sliderUsablePositionMax =
        bb.Max[axis] - grabPadding - grabSize * 0.5f - sliderStyle.activeAreaPadding();

    // Process interacting with the slider
    bool valueChanged = false;
    if ( g.ActiveId == id )
    {
        bool set_new_value = false;
        float clicked_t = 0.0f;
        if ( g.ActiveIdSource == ImGuiInputSource_Mouse )
        {
            if ( !g.IO.MouseDown[0] )
            {
                ImGui::ClearActiveID();
            }
            else
            {
                const float mouse_abs_pos = g.IO.MousePos[axis];

                if ( sliderUsableSize > 0.0f )
                    clicked_t = ImSaturate(
                        ( mouse_abs_pos - g.SliderGrabClickOffset - sliderUsablePositionMin ) / sliderUsableSize );

                set_new_value = true;
            }
        }

        if ( set_new_value )
            if ( ( g.LastItemData.ItemFlags & ImGuiItemFlags_ReadOnly ) || ( flags & ImGuiSliderFlags_ReadOnly ) )
                set_new_value = false;

        if ( set_new_value )
        {
            T v_new = OwnScaleValueFromRatio( clicked_t, v_min, v_max );

            // Apply result
            if ( *value != v_new )
            {
                *value = v_new;
                valueChanged = true;
            }
        }
    }

    if ( sliderSize < 1.0f )
    {
        *outActiveStageBB = ImRect( bb.Min, bb.Min );
    }
    else
    {
        // Output grab position so it can be displayed by the caller
        float grab_t = OwnScaleRatioFromValue( *value, v_min, v_max );

        const float grabPosition = ImLerp( sliderUsablePositionMin, sliderUsablePositionMax, grab_t );

        *outActiveStageBB = ImRect(
            grabPosition - grabSize * 0.5f, bb.Min.y + grabPadding, grabPosition + grabSize * 0.5f,
            bb.Max.y - grabPadding );
    }

    return valueChanged;
}

bool StageSliderContinuous(
    const char* label, const ImVec2& sliderRect, const ImRect& totalWidgetRect, void* p_data, const void* p_min,
    const void* p_max, const StageSliderStyle& sliderStyle )
{
    ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp;
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if ( window->SkipItems )
        return false;

    ImGuiContext* context = ImGui::GetCurrentContext();
    const ImGuiStyle& style = context->Style;
    const ImGuiID id = window->GetID( label );
    const bool stageSliderDisabled = ( context->CurrentItemFlags & ImGuiItemFlags_Disabled );

    ImVec2 frameMin = window->DC.CursorPos; // + ImVec2( 0, sliderStyle.sliderVerticalOffset() );
    const ImRect frameBB(
        frameMin, frameMin + ImVec2( sliderRect.x, 2 * sliderStyle.stageHeight() + sliderStyle.upperLowerSpacing() ) );
    const ImRect totalBB( frameMin, frameMin + sliderRect );

    ImGui::ItemSize( totalBB, style.FramePadding.y );
    if ( !ImGui::ItemAdd( totalBB, id, &frameBB ) )
        return false;

    ImRect hoverableArea = frameBB;
    hoverableArea.Add( ImVec2( hoverableArea.Min.x, totalWidgetRect.Min.y ) );
    hoverableArea.Add( ImVec2( hoverableArea.Min.x, totalWidgetRect.Max.y ) );

    const bool hovered = ImGui::ItemHoverable( hoverableArea, id, context->LastItemData.ItemFlags );
    const bool clicked = hovered && ImGui::IsMouseClicked( 0, ImGuiInputFlags_None, id );
    const bool makeActive = ( clicked || context->NavActivateId == id );

    if ( makeActive )
    {
        if ( clicked )
        {
            ImGui::SetKeyOwner( ImGuiKey_MouseLeft, id );
        }

        ImGui::SetActiveID( id, window );
        ImGui::SetFocusID( id, window );
        ImGui::FocusWindow( window );
        context->ActiveIdUsingNavDirMask |= ( 1 << ImGuiDir_Left ) | ( 1 << ImGuiDir_Right );
    }

    ImGui::RenderNavCursor( frameBB, id );

    {
        const ImVec2 min = frameBB.Min;
        const ImVec2 max =
            ImVec2( frameBB.Max.x + sliderStyle.firstStageOffset(), frameBB.Min.y + sliderStyle.stageHeight() );
        window->DrawList->AddRectFilled(
            min, max, sliderStyle.continuousPlayerSliderColor().getUInt32(), 2, ImDrawFlags_RoundCornersAll );
    }

    {
        const ImVec2 min = frameBB.Min + ImVec2( 0.f, sliderStyle.stageHeight() + sliderStyle.upperLowerSpacing() );
        const ImVec2 max = ImVec2(
            frameBB.Max.x + sliderStyle.firstStageOffset(),
            frameBB.Min.y + 2 * sliderStyle.stageHeight() + sliderStyle.upperLowerSpacing() );
        window->DrawList->AddRectFilled(
            min, max, sliderStyle.continuousPlayerSliderColor().getUInt32(), 2, ImDrawFlags_RoundCornersAll );
    }

    // Slider behavior
    ImRect activeStageBB;
    bool valueChanged = false;

    valueChanged = StageSliderBehavior<float>(
        frameBB, id, (float*)p_data, *(const float*)p_min, *(const float*)p_max, flags, &activeStageBB, sliderStyle );
    if ( valueChanged )
        ImGui::MarkItemEdited( id );

    float fontSize = ImGui::GetFontSize();

    auto drawCaption = [&]( const ImVec2& textPos, const std::string& label )
    {
        auto textColor = sliderStyle.markLabelColor();

        if ( stageSliderDisabled )
        {
            textColor = sliderStyle.disabledMarkLabeColor();
        }

        window->DrawList->AddText( ImGui::GetFont(), fontSize, textPos, textColor.getUInt32(), label.c_str() );
    };

    const float stageWidth = sliderStyle.stageWidth();
    const float stageHeight = sliderStyle.stageHeight();

    // draw active stage
    MR::Color activeStageColor = sliderStyle.activeStageColor();
    if ( stageSliderDisabled )
        activeStageColor = sliderStyle.disabledStageColor();

    activeStageBB.Max = activeStageBB.Min + ImVec2( stageWidth, stageHeight );
    const ImRect upperFrame = activeStageBB;
    ImRect stageAreaRect = activeStageBB;

    activeStageBB.Min = activeStageBB.Min + ImVec2( 0.f, stageHeight + sliderStyle.upperLowerSpacing() );
    activeStageBB.Max = activeStageBB.Max + ImVec2( 0.f, stageHeight + sliderStyle.upperLowerSpacing() );
    const ImRect lowerFrame = activeStageBB;
    stageAreaRect.Add( activeStageBB );

    stageAreaRect.Add( ImVec2( activeStageBB.Min.x, totalWidgetRect.Min.y ) );
    stageAreaRect.Add( ImVec2( activeStageBB.Min.x, totalWidgetRect.Max.y ) );

    MR::Color rectColor = sliderStyle.activeStageRectangleColor();
    window->DrawList->AddRectFilled(
        stageAreaRect.Min, stageAreaRect.Max, rectColor.getUInt32(), 3.f, ImDrawFlags_RoundCornersAll );

    window->DrawList->AddRectFilled(
        upperFrame.Min, upperFrame.Max, activeStageColor.getUInt32(), 2, ImDrawFlags_RoundCornersAll );
    window->DrawList->AddRectFilled(
        lowerFrame.Min, lowerFrame.Max, activeStageColor.getUInt32(), 2, ImDrawFlags_RoundCornersAll );

    // draw Initial and Final marks
    {
        const std::string stageLabel = s_tr( "Initial" );
        ImVec2 textPos( frameBB.Min.x + stageWidth * .5f, frameBB.Min.y + sliderStyle.stageTextOffset() );
        const auto textSize = ImGui::CalcTextSize( stageLabel.c_str() );
        textPos.x -= textSize.x * .5f;
        drawCaption( textPos, stageLabel );
    }

    {
        const std::string stageLabel = s_tr( "Final" );
        ImVec2 textPos( frameBB.Max.x - stageWidth * .5f, frameBB.Min.y + sliderStyle.stageTextOffset() );
        const auto textSize = ImGui::CalcTextSize( stageLabel.c_str() );
        textPos.x -= textSize.x * .5f;
        drawCaption( textPos, stageLabel );
    }

    return valueChanged;
}

// With biteJumpMark, extra mark stageMax + 1 after final stands for bite jump stage
bool StageSliderDiscrete(
    const ImVec2& sliderRect, const ImRect& totalWidgetRect, int& activeStage, int stageMin, int stageMax,
    const int maxStageUpper, const int maxStageLower, const bool biteJumpMark, const StageSliderStyle& sliderStyle,
    bool doSwitchStageOnMouseRelease )
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    ImGuiContext* context = ImGui::GetCurrentContext();

    const bool stageSliderDisabled = ( context->CurrentItemFlags & ImGuiItemFlags_Disabled );

    // Safeguard against click working through another ImGui window
    ImGuiWindow* hoveredWindow = context->HoveredWindow;
    ImGuiWindow* stagesWindow = ImGui::FindWindowByName( STAGE_PLAYER_IMGUI_NAME );
    const bool allowStageSwitch = ( !hoveredWindow || hoveredWindow == stagesWindow );

    const float stageHeight = sliderStyle.stageHeight();
    const float stagesPadding = sliderStyle.stagesPadding();
    const float upperLowerSpacing = sliderStyle.upperLowerSpacing();

    ImVec2 frameMin = window->DC.CursorPos;

    // Tell ImGUI the size of our custom widget
    const ImRect frameBB( frameMin, frameMin + sliderRect );
    ImGui::ItemSize( frameBB, context->Style.FramePadding.y );

    if ( stageSliderDisabled )
        return false;

    auto drawStageMark = [&]( const ImRect frame, bool isPostFinal, bool isHighlighted, bool isBeforeActive )
    {
        auto markColor = sliderStyle.markColor();

        if ( stageSliderDisabled )
        {
            markColor = sliderStyle.disableBackgroundColor();
        }
        else if ( isHighlighted )
        {
            markColor = sliderStyle.markHighlightColor();
        }
        else if ( isPostFinal )
        {
            markColor = sliderStyle.disableBackgroundColor();
        }
        if ( isBeforeActive )
        {
            markColor = sliderStyle.beforeActiveStageColor();
        }
        window->DrawList->AddRectFilled( frame.Min, frame.Max, markColor.getUInt32(), sliderStyle.stageRounding() );
    };

    auto drawStageNumber = [&]( const ImVec2& textPos, const std::string& label )
    {
        auto textColor = sliderStyle.markLabelColor();

        if ( stageSliderDisabled )
        {
            textColor = sliderStyle.disabledMarkLabeColor();
        }

        window->DrawList->AddText(
            ImGui::GetFont(), ImGui::GetFontSize(), textPos, textColor.getUInt32(), label.c_str() );
    };

    std::vector<ImVec2> stageMarks;
    bool doShowLessStageNumbers = false;
    float stageWidth = sliderStyle.stageWidth();

    uint32_t intervalsCount = ( stageMax > stageMin ) ? ( stageMax - stageMin ) : 0;
    if ( biteJumpMark )
        ++intervalsCount;
    const size_t biteJumpIndex = size_t( stageMax ) + 1;
    if ( intervalsCount == 0 )
    {
        stageMarks.push_back( frameBB.Min + ImVec2( sliderStyle.firstStageOffset(), stagesPadding ) );
    }
    else
    {
        if ( sliderStyle.drawOnlyInitialAndFinalMark )
            intervalsCount = 1;

        const float activeAreaWidth = frameBB.GetWidth();
        const float intervalLength = ( intervalsCount > 0 ) ? ( activeAreaWidth / ( intervalsCount + 1 ) ) : 0.f;

        if ( stageWidth > intervalLength - sliderStyle.stagesSpacing() )
        {
            doShowLessStageNumbers = true;
        }

        stageWidth = intervalLength - sliderStyle.stagesSpacing();

        const float upperMarkY = stagesPadding;
        for ( size_t i = 0; i < intervalsCount + 1; ++i )
            stageMarks.push_back(
                frameBB.Min + ImVec2( sliderStyle.firstStageOffset() + intervalLength * i, upperMarkY ) );
    }

    bool valueChanged = false;
    bool stageMarkHovered = false;

    // Drag-capture: a press that starts on the scale begins a drag we own (via ActiveId). While it is
    // held we pick the stage by the cursor's X projection onto the scale (ignoring Y and the
    // window-hover gate), so the active block keeps following the mouse even after the cursor left the
    // player band. A press that started elsewhere (e.g. camera orbit) never captures this id, so it
    // cannot switch stages.
    const ImGuiID dragId = window->GetID( "##StageSliderDiscreteDrag" );
    const ImRect scaleArea(
        ImVec2( stageMarks.front().x, totalWidgetRect.Min.y ),
        ImVec2( stageMarks.back().x + stageWidth, totalWidgetRect.Max.y ) );
    if ( allowStageSwitch && context->ActiveId != dragId && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) &&
         scaleArea.Contains( ImGui::GetMousePos() ) )
        ImGui::SetActiveID( dragId, window );
    const bool draggingScale = ( context->ActiveId == dragId );
    if ( draggingScale )
    {
        // Keep our ActiveId alive every frame while the button is held. Otherwise ImGui auto-clears it
        // at the next frame start (the id isn't ItemAdd'd), and the drag would die the moment the cursor
        // leaves the player window for the viewport (where the hover fallback path doesn't apply).
        if ( ImGui::IsMouseDown( ImGuiMouseButton_Left ) )
            ImGui::KeepAliveID( dragId );
        else
            ImGui::ClearActiveID();
    }

    // Vertical hit/highlight band for stage i (full widget height at that mark's X).
    auto stageAreaRectFor = [&]( size_t i )
    {
        const ImRect upperFrame = { stageMarks[i], stageMarks[i] + ImVec2( stageWidth, stageHeight ) };
        const ImRect lowerFrame = {
            stageMarks[i] + ImVec2( 0.f, stageHeight + upperLowerSpacing ),
            stageMarks[i] + ImVec2( 0.f, stageHeight + upperLowerSpacing ) + ImVec2( stageWidth, stageHeight ) };
        ImRect r = upperFrame;
        r.Add( lowerFrame );
        r.Add( ImVec2( stageMarks[i].x, totalWidgetRect.Min.y ) );
        r.Add( ImVec2( stageMarks[i].x, totalWidgetRect.Max.y ) );
        return r;
    };

    // Hit-test in a separate pass BEFORE drawing, so the whole frame renders with a single, finalized
    // active stage. Previously the switch happened mid-draw, so on a fast move the old block still got
    // its active highlight this frame while the new one lit up too -> flicker. While dragging, only the
    // cursor's X is used (projected onto the band); plain hover uses the true 2D position + window gate.
    int hoveredIndex = -1;
    for ( size_t i = 0; i < stageMarks.size(); ++i )
    {
        const ImRect area = stageAreaRectFor( i );
        ImVec2 hitPoint = ImGui::GetMousePos();
        if ( draggingScale )
            hitPoint.y = area.GetCenter().y;
        if ( ( draggingScale || allowStageSwitch ) && area.Contains( hitPoint ) )
        {
            hoveredIndex = int( i );
            break;
        }
    }
    stageMarkHovered = ( hoveredIndex >= 0 );

    // Commit the switch before drawing (down-mode: while held; release-mode: on release).
    if ( hoveredIndex >= 0 && hoveredIndex != activeStage )
    {
        const bool doSwitch = doSwitchStageOnMouseRelease ? ImGui::IsMouseReleased( ImGuiMouseButton_Left )
                                                          : ImGui::IsMouseDown( ImGuiMouseButton_Left );
        if ( doSwitch )
        {
            activeStage = hoveredIndex;
            valueChanged = true;
        }
    }

    // draw stage marks (single consistent pass with the finalized active/hovered stage)
    for ( size_t i = 0; i < stageMarks.size(); ++i )
    {
        const ImRect upperFrame = { stageMarks[i], stageMarks[i] + ImVec2( stageWidth, stageHeight ) };
        const ImRect lowerFrame = {
            stageMarks[i] + ImVec2( 0.f, stageHeight + upperLowerSpacing ),
            stageMarks[i] + ImVec2( 0.f, stageHeight + upperLowerSpacing ) + ImVec2( stageWidth, stageHeight ) };

        const bool isBiteJump = biteJumpMark && i == biteJumpIndex;
        std::string stageNumberLabel;
        if ( isBiteJump )
            stageNumberLabel = "BJ";
        else if ( sliderStyle.drawOnlyInitialAndFinalMark )
            stageNumberLabel = i == 0 ? s_tr( "Initial" ) : s_tr( "Final" );
        else
            stageNumberLabel = std::to_string( i );

        ImVec2 textPos = addVec( stageMarks[i], { stageWidth * .5f, sliderStyle.stageTextOffset() } );
        const auto textSize = ImGui::CalcTextSize( stageNumberLabel.c_str() );
        textPos.x -= textSize.x * .5f;

        const ImRect stageAreaRect = stageAreaRectFor( i );
        const bool isActive = ( int( i ) == activeStage );
        const bool isHovered = ( int( i ) == hoveredIndex );

        if ( isActive ) // highlight active stage
        {
            MR::Color rectColor = sliderStyle.activeStageRectangleColor();
            window->DrawList->AddRectFilled(
                stageAreaRect.Min, stageAreaRect.Max, rectColor.getUInt32(), 3.f, ImDrawFlags_RoundCornersAll );
        }
        else if ( isHovered ) // highlight hovered stage
        {
            MR::Color rectColor = sliderStyle.highlightedStageRectangleColor();
            window->DrawList->AddRectFilled(
                stageAreaRect.Min, stageAreaRect.Max, rectColor.getUInt32(), 3.f, ImDrawFlags_RoundCornersAll );
        }

        const bool showNumber = isBiteJump || !( doShowLessStageNumbers && ( i % 5 != 0 ) );
        if ( showNumber )
        {
            drawStageNumber( textPos, stageNumberLabel );
        }
        const bool isBeforeActive = int( i ) < activeStage;
        // Bite jump stage moves no teeth, so its tracks stay grey as past final ones
        {
            const bool isPostFinal = isBiteJump || i > maxStageUpper;
            drawStageMark( upperFrame, isPostFinal, isHovered, isBeforeActive );
        }

        {
            const bool isPostFinal = isBiteJump || i > maxStageLower;
            drawStageMark( lowerFrame, isPostFinal, isHovered, isBeforeActive );
        }
    }

    if ( !stageMarkHovered )
    {
        valueChanged = false;
    }

    // draw active stage
    MR::Color activeStageColor = sliderStyle.activeStageColor();
    if ( stageSliderDisabled )
    {
        activeStageColor = sliderStyle.disabledStageColor();
    }

    window->DrawList->AddRectFilled(
        stageMarks[activeStage], stageMarks[activeStage] + ImVec2( stageWidth, stageHeight ),
        activeStageColor.getUInt32(), 2, ImDrawFlags_RoundCornersAll );

    window->DrawList->AddRectFilled(
        stageMarks[activeStage] + ImVec2( 0.f, stageHeight + upperLowerSpacing ),
        stageMarks[activeStage] + ImVec2( stageWidth, 2 * stageHeight + upperLowerSpacing ),
        activeStageColor.getUInt32(), 2, ImDrawFlags_RoundCornersAll );

    return valueChanged;
}

// Drawn by hand, so no UI:: widget registers the scale with the test engine
std::optional<int> sStageFromTestEngine(
    const int activeStage, const int firstStage, const int lastStage, const std::string& disableReason )
{
    // equal bounds would mean no bounds to the test engine
    const std::string disabledReason =
        disableReason.empty() && firstStage == lastStage ? std::string( "The case has one stage." ) : disableReason;
    const MR::UI::TestEngine::TreeGuard playerGroup( "StagePlayer" );
    const auto simulatedStage = MR::UI::TestEngine::createValue(
        "Stage", activeStage, firstStage, lastStage, true, { .disabledReason = disabledReason } );
    std::optional<int> pickedStage;
    if ( simulatedStage && disabledReason.empty() && *simulatedStage >= firstStage && *simulatedStage <= lastStage &&
         *simulatedStage != activeStage )
        pickedStage = *simulatedStage;
    return pickedStage;
}

const StyleConfigParameters& getConfigParameters()
{
    return MLHelpers::getConfig<StyleConfigParameters, "technical.StagePlayer">();
}

// A colour of a style of the styles json. A missing one is a mistake in the configuration rather than
// something to paint over quietly, so it comes back magenta and says so in the log.
MR::Color sStyleColor( const char* styleName, const ImGuiCol_ key )
{
    if ( const auto style = HelpersUI::StyleManager::instance().getStyle( styleName ) )
    {
        if ( const auto color = style->tryGetImGuiColor( key ) )
            return *color;
    }
    Logs::error( "StagePlayer: the style {} says nothing about the colour {}", styleName, int( key ) );
    return MR::Color( 255, 0, 255 );
}

// The one colour of ours that has no ImGui counterpart: what an icon on a button is painted with.
MR::Color sStyleIconColor( const char* styleName )
{
    if ( const auto style = HelpersUI::StyleManager::instance().getStyle( styleName ) )
    {
        if ( const auto color = style->tryGetIconColor() )
            return *color;
    }
    Logs::error( "StagePlayer: the style {} says nothing about the colour of an icon", styleName );
    return MR::Color( 255, 0, 255 );
}

constexpr char cPlayerStyle[] = "StagePlayer";
constexpr char cActiveStageStyle[] = "StagePlayerActiveStage";
constexpr char cSliderStyle[] = "StageSlider";
constexpr char cSliderActiveStageStyle[] = "StageSliderActiveStage";

} // namespace

MR::Color StageSliderStyle::beforeActiveStageColor() const
{
    return sStyleColor( cSliderStyle, ImGuiCol_ButtonActive );
}

MR::Color StageSliderStyle::activeStageColor() const
{
    return sStyleColor( cSliderActiveStageStyle, ImGuiCol_Button );
}

MR::Color StageSliderStyle::highlightedStageRectangleColor() const
{
    return sStyleColor( cSliderActiveStageStyle, ImGuiCol_FrameBgHovered );
}

MR::Color StageSliderStyle::activeStageRectangleColor() const
{
    return sStyleColor( cSliderActiveStageStyle, ImGuiCol_WindowBg );
}

MR::Color StageSliderStyle::markColor() const
{
    return sStyleColor( cSliderStyle, ImGuiCol_Button );
}

MR::Color StageSliderStyle::markHighlightColor() const
{
    return sStyleColor( cSliderStyle, ImGuiCol_ButtonHovered );
}

MR::Color StageSliderStyle::markLabelColor() const
{
    return sStyleColor( cSliderStyle, ImGuiCol_Text );
}

MR::Color StageSliderStyle::disableBackgroundColor() const
{
    return sStyleColor( cSliderStyle, ImGuiCol_FrameBg );
}

MR::Color StageSliderStyle::disabledMarkLabeColor() const
{
    return sStyleColor( cSliderStyle, ImGuiCol_TextDisabled );
}

MR::Color StageSliderStyle::disabledStageColor() const
{
    return sStyleColor( cSliderActiveStageStyle, ImGuiCol_FrameBg );
}

MR::Color StageSliderStyle::continuousPlayerSliderColor() const
{
    return sStyleColor( cSliderStyle, ImGuiCol_SliderGrab );
}

struct StagePlayerStyle : public BaseDialogStyle
{
    StyleConfigParameters params;

    StagePlayerStyle() { params = getConfigParameters(); }

    // The colours come from the styles json, where a name of the palette can stand for one, so an
    // account that brands itself gets the player with it and overrides nothing. They are read at every
    // call rather than kept, since a theme can change while the application runs.
    MR::Color activeStageLabelColor() const { return sStyleColor( cActiveStageStyle, ImGuiCol_FrameBg ); }
    MR::Color activeStageLabelFontColor() const { return sStyleColor( cActiveStageStyle, ImGuiCol_Text ); }
    MR::Color activeStageLabelBorderColor() const { return sStyleColor( cActiveStageStyle, ImGuiCol_Border ); }
    MR::Color buttonColor() const { return sStyleColor( cPlayerStyle, ImGuiCol_Button ); }
    MR::Color buttonHighlightedColor() const { return sStyleColor( cPlayerStyle, ImGuiCol_ButtonHovered ); }
    MR::Color buttonMarkColor() const { return sStyleIconColor( cPlayerStyle ); }
    MR::Color backgroundColor() const { return sStyleColor( cPlayerStyle, ImGuiCol_WindowBg ); }
    MR::Color disabledBackgroundColor() const { return sStyleColor( cPlayerStyle, ImGuiCol_FrameBg ); }
    MR::Color disabledMarkColor() const { return sStyleColor( cPlayerStyle, ImGuiCol_TextDisabled ); }
    MR::Color textColor() const { return sStyleColor( cPlayerStyle, ImGuiCol_Text ); }

    // style and sizes
    float activeStageLabelWidth() const { return scaleScreenPoint( getConfigParameters().activeStageLabelWidth ); };
    float activeStageLabelHeight() const { return scaleScreenPoint( getConfigParameters().activeStageLabelHeight ); };
    float activeStageLabelRounding() const
    {
        return scaleScreenPoint( getConfigParameters().activeStageLabelRounding );
    };
    float activeStageLabelFontSize() const
    {
        return scaleScreenPoint( getConfigParameters().activeStageLabelFontSize );
    };
    float playButtonSize() const { return scaleScreenPoint( getConfigParameters().playButtonSize ); };
    float navButtonSize() const { return scaleScreenPoint( getConfigParameters().navButtonSize ); };
    float playButtonIconSize() const { return scaleScreenPoint( getConfigParameters().playButtonIconSize ); };
    float navButtonIconSize() const { return scaleScreenPoint( getConfigParameters().navButtonIconSize ); };
    float buttonPlayCornerRadius() const { return scaleScreenPoint( getConfigParameters().buttonPlayCornerRadius ); }
    float buttonNavCornerRadius() const { return scaleScreenPoint( getConfigParameters().buttonNavCornerRadius ); }
    float horizontalOffset() const { return scaleScreenPoint( getConfigParameters().horizontalOffset ); };
    int frameTimeout() const { return getConfigParameters().frameTimeout; };
    bool drawOnlyInitialAndFinalMarkInAnimation() const
    {
        return getConfigParameters().drawOnlyInitialAndFinalMarkInAnimation;
    };
};

StagePlayerPlugin::StagePlayerPlugin() : SmileBasePlugin( "Stage Player" )
{
    sInstance = this;
    viewport_ = { { 0, 0 }, { 0, 0 } };
}

StagePlayerPlugin::~StagePlayerPlugin() noexcept
{
    sInstance = nullptr;
}

StagePlayerPlugin* StagePlayerPlugin::instance()
{
    return sInstance;
}

std::string StagePlayerPlugin::disableReason_() const
{
    return {};
}

void StagePlayerPlugin::createDialogStyle_()
{
    style_ = std::make_unique<StagePlayerStyle>();
    sliderStyle_ = MLHelpers::getConfig<StageSliderStyle, "technical.StageSliderStyle">();
}

void StagePlayerPlugin::reloadConfigParams_()
{
    SmileBasePlugin::reloadConfigParams_();
    createDialogStyle_();
}

std::shared_ptr<StagePlayerStyle> StagePlayerPlugin::style() const
{
    return std::dynamic_pointer_cast<StagePlayerStyle>( style_ );
}

StyleConfigParameters& StagePlayerPlugin::params()
{
    return style()->params;
}

void StagePlayerPlugin::init( MR::Viewer* v )
{
    Logs::info( "StagePlayerPlugin initialized" );
    MR::ViewerPlugin::init( v );
    MR::MultiListener<MR::PreDrawListener>::connect( viewer );
}

void StagePlayerPlugin::shutdown()
{
    MR::MultiListener<MR::PreDrawListener>::disconnect();
    isPlaying_ = false;
    autoPlayExecutor_.stop();
}

float StagePlayerPlugin::panelHeight()
{
    const float height = MLHelpers::getConfig<float, "technical.BaseDialogStyle.bottomPanelHeight">();
    return height * MR::UI::scale();
}

void StagePlayerPlugin::setViewport( const MR::Box2f& viewport )
{
    viewport_ = viewport;
}

void StagePlayerPlugin::preDraw_()
{
    // Covers the animation mode too: a long operation such as Save reads the scene on its worker
    if ( isPlaying() && MR::ProgressBar::isOrdered() )
        stopPlaying();

    if ( isBlocked() )
        ImGui::BeginDisabled();

    const ImVec2 startPos = convertToIm( viewport_.min );
    const ImVec2 finPos = convertToIm( viewport_.max );
    const ImVec2 winSize = { 0.f, isActive() ? style()->bottomPanelHeight() * MR::UI::scale() : 0.f };
    const auto ribbonHeight = getMenuProperties().ribbonHeight * MR::UI::scale();
    ImVec2 winPos = ImGui::GetMainViewport()->Pos;

    MR::ImGuiMV::SetNextWindowPosMainViewport( startPos, ImGuiCond_Always );
    ImGui::SetNextWindowSize( winSize );
    ImGui::Begin(
        STAGE_PLAYER_IMGUI_NAME, nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking );

    auto drawList = ImGui::GetBackgroundDrawList();
    if ( isActive() )
    {
        drawList->AddRectFilled(
            addVec( winPos, startPos ), addVec( winPos, finPos ), style()->backgroundColor().getUInt32() );
    }

    if ( isActive() && viewport_.min.y > ribbonHeight )
    {
        MR::ImGuiMV::SetNextWindowPosMainViewport( startPos, ImGuiCond_Always );

        // Navigation buttons
        ImVec2 controlStartPos = { style()->horizontalOffset() * 3, style()->horizontalOffset() };
        ImGui::SetCursorPos( controlStartPos );
        ImVec2 navButtonPadding = {
            ( style()->navButtonSize() - style()->navButtonIconSize() ) / 2,
            ( style()->navButtonSize() - style()->navButtonIconSize() ) / 2 };

        float navButtonYPos = ( finPos.y - startPos.y - style()->navButtonSize() ) / 2;

        auto oldFramePaddingStyle = ImGui::GetStyle().FramePadding;
        float oldFrameRoundingStyle = ImGui::GetStyle().FrameRounding;
        MLHELPERS_FINALLY(ImGui::GetStyle().FrameRounding = oldFrameRoundingStyle;
        ImGui::GetStyle().FramePadding = oldFramePaddingStyle;);

        ImGui::PushStyleColor( ImGuiCol_Text, convertToIm( style()->buttonMarkColor() ) );
        ImGui::PushStyleColor( ImGuiCol_FrameBg, convertToIm( style()->buttonColor() ) );
        ImGui::PushStyleColor( ImGuiCol_ButtonHovered, convertToIm( style()->buttonHighlightedColor() ) );
        ImGui::PushStyleColor( ImGuiCol_Button, convertToIm( style()->buttonColor() ) );
        ImGui::PushStyleColor( ImGuiCol_ButtonActive, convertToIm( style()->buttonColor() ) );
        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style()->horizontalOffset(), style()->horizontalOffset() } );
        ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 1.0f );

        MR::Vector2f navIconSize = { style()->navButtonIconSize(), style()->navButtonIconSize() };
        MR::Vector2f navButtonRect = { style()->navButtonSize(), style()->navButtonSize() };

        if ( style()->params.activeStageLabelOnLeft )
            drawActiveStageLabel_( drawList, startPos, finPos );
        else
            drawPlayButton_( startPos, finPos );

        ImGui::GetStyle().FrameRounding = style()->buttonNavCornerRadius();
        ImGui::GetStyle().FramePadding = navButtonPadding;

        const bool backAvailable = canSwitchToPreviousStep_();
        const bool forwardAvailable = canSwitchToNextStep_();

        // Why the whole row is dead - the buttons stay on screen, so the reason belongs on them.
        // Empty while stepping is possible, and then a button is grey only for having nowhere to go
        const std::string disableReason = StageNavigation::disableReason();

        if ( !backAvailable )
        {
            ImGui::BeginDisabled();
            ImGui::PushStyleColor( ImGuiCol_Button, convertToIm( style()->disabledBackgroundColor() ) );
            ImGui::PushStyleColor( ImGuiCol_Text, convertToIm( style()->disabledMarkColor() ) );
        }

        ImGui::SameLine();
        ImGui::SetCursorPosY( navButtonYPos );

        if ( sPlayerButton( cJumpBackIcon, navIconSize, "##jumpBackButton", navButtonRect ) )
        {
            stopPlaying();
            StageNavigation::goInitial();
        }
        ImGuiHelpers::setDisabledTooltipIfHovered( disableReason.c_str() );

        ImGui::SameLine();
        ImGui::SetCursorPosY( navButtonYPos );

        if ( sPlayerButton( cStepBackIcon, navIconSize, "##backButton", navButtonRect ) )
        {
            stopPlaying();
            if ( canSwitchToPreviousStep_() )
            {
                switchToPreviousStep_();
            }
        }
        ImGuiHelpers::setDisabledTooltipIfHovered( disableReason.c_str() );

        if ( !backAvailable )
        {
            ImGui::EndDisabled();
            ImGui::PopStyleColor( 2 );
        }

        if ( style()->params.activeStageLabelOnLeft )
            drawPlayButton_( startPos, finPos );
        else
            drawActiveStageLabel_( drawList, startPos, finPos );

        ImGui::GetStyle().FrameRounding = style()->buttonNavCornerRadius();
        ImGui::GetStyle().FramePadding = navButtonPadding;

        ImGui::SameLine();
        ImGui::SetCursorPosY( navButtonYPos );

        if ( !forwardAvailable )
        {
            ImGui::BeginDisabled();
            ImGui::PushStyleColor( ImGuiCol_Button, convertToIm( style()->disabledBackgroundColor() ) );
            ImGui::PushStyleColor( ImGuiCol_Text, convertToIm( style()->disabledMarkColor() ) );
        }

        if ( sPlayerButton( cStepForwardIcon, navIconSize, "##forwardButton", navButtonRect ) )
        {
            stopPlaying();
            if ( canSwitchToNextStep_() )
            {
                switchToNextStep_();
            }
        }
        ImGuiHelpers::setDisabledTooltipIfHovered( disableReason.c_str() );

        ImGui::SameLine();
        ImGui::SetCursorPosY( navButtonYPos );

        if ( sPlayerButton( cJumpForwardIcon, navIconSize, "##jumpForwardButton", navButtonRect ) )
        {
            stopPlaying();
            StageNavigation::goFinal();
        }
        ImGuiHelpers::setDisabledTooltipIfHovered( disableReason.c_str() );
        if ( !forwardAvailable )
        {
            ImGui::EndDisabled();
            ImGui::PopStyleColor( 2 );
        }

        ImGui::SameLine();

        const ImVec2 windowPos = ImGui::GetWindowPos();
        const ImRect totalWidgetRect( windowPos, windowPos + winSize );

        // Player
        const ImVec2 sliderRect = {
            finPos.x - startPos.x - ImGui::GetCursorPosX() - style()->horizontalOffset() * 8, 20.f };
        const int minVal = DataModel::StageController::instance().getInitial().index;
        const int maxVal = DataModel::StageController::instance().getFinal().index;

        const int maxValUpper = DataModel::lastStageOf( JawType::Upper );
        const int maxValLower = DataModel::lastStageOf( JawType::Lower );

        float stagePlayerX = ImGui::GetCursorPosX() + 4 * style()->horizontalOffset();
        ImGui::SetCursorPosX( stagePlayerX );
        ImGui::SetCursorPosY( navButtonYPos + style()->navButtonSize() / 2.f - sliderStyle_.stagesSpacing() );

        if ( isAnimatingMode() )
        {
            sliderStyle_.drawOnlyInitialAndFinalMark = style()->drawOnlyInitialAndFinalMarkInAnimation();
            // Animation goes one past final, to bite jump stage, when there is one
            auto& biteJump = VirtualBiteController::instance();
            const bool biteJumpEnd = biteJump.hasBiteJumpStage();
            float minPos = (float)minVal, maxPos = (float)maxVal + ( biteJumpEnd ? 1.f : 0.f );
            auto* animation = AnimationPlugin::instance();
            float pos = animation->getPos();
            // An idle animation stands on the active stage, and its frames are rebuilt only by the next
            // play: the handle is read from the stage itself, so showing the jump moves it to its stage
            if ( !animation->isAnimatingActive() )
                pos = (float)DataModel::StageController::instance().getActive().index +
                    ( biteJump.isOnBiteJumpStage() ? 1.f : 0.f );
            if ( StageSliderContinuous(
                     "##Animation", sliderRect, totalWidgetRect, &pos, &minPos, &maxPos, sliderStyle_ ) )
            {
                AnimationPlugin::instance()->setPos( pos );
            }
        }
        else
        {
            sliderStyle_.drawOnlyInitialAndFinalMark = false;
            auto& biteJump = VirtualBiteController::instance();
            const bool biteJumpMark = biteJump.hasBiteJumpStage();
            const int biteJumpIndex = maxVal + 1;
            int activeStage =
                biteJump.isOnBiteJumpStage() ? biteJumpIndex : DataModel::StageController::instance().getActive().index;
            bool stagePicked = StageSliderDiscrete(
                sliderRect, totalWidgetRect, activeStage, minVal, maxVal, maxValUpper, maxValLower, biteJumpMark,
                sliderStyle_, doSwitchStageOnMouseRelease_ );
            if ( const auto simulatedStage =
                     sStageFromTestEngine( activeStage, minVal, biteJumpMark ? biteJumpIndex : maxVal, disableReason ) )
            {
                activeStage = *simulatedStage;
                stagePicked = true;
            }
            if ( stagePicked )
            {
                if ( biteJumpMark && activeStage == biteJumpIndex )
                {
                    biteJump.enterBiteJumpStage();
                }
                else
                {
                    // Final picked from bite jump stage is no switch of stage, so it is left here
                    biteJump.leaveBiteJumpStage();
                    (void)DataModel::StageController::instance().switchTo( { activeStage } );
                }
            }
        }

        ImGui::PopStyleVar( 2 );
        ImGui::PopStyleColor( 5 );
    }
    ImGui::End();
    if ( isBlocked() )
    {
        ImGui::EndDisabled();
    }
}

void StagePlayerPlugin::drawActiveStageLabel_( ImDrawList* drawList, const ImVec2& startPos, const ImVec2& finPos )
{
    ImGui::SameLine();
    const float activeStageLabelYPos = ( finPos.y - startPos.y - style()->activeStageLabelHeight() ) / 2;
    ImGui::SetCursorPosY( activeStageLabelYPos );

    const auto borderSize = 2.f * MR::UI::scale();

    const ImVec2 cursorPos = ImGui::GetCursorScreenPos();
    const ImVec2 size = { style()->activeStageLabelWidth(), style()->activeStageLabelHeight() };
    drawList->AddRectFilled(
        cursorPos, cursorPos + size, style()->activeStageLabelColor().getUInt32(),
        style()->activeStageLabelRounding() );

    const std::string activeStageLabel = VirtualBiteController::instance().isOnBiteJumpStage()
        ? "BJ"
        : std::to_string( DataModel::StageController::instance().getActive().index );

    ImRect bbox;
    bbox.Min = cursorPos + borderSize;
    bbox.Max = addVec( bbox.Min, size - 2.f * borderSize );

    const float fontSize = style()->activeStageLabelFontSize();

    auto font = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::SemiBold );
    if ( font )
        ImGui::PushFont( font, 0.f );

    if ( editingStage_ )
    {
        // MR::getViewerInstance().incrementForceRedrawFrames( 1 );
        const auto editFontSize = fontSize * .8f;
        ImGui::PushFont( nullptr, editFontSize / MR::UI::scale() );
        const auto textWidth = ImGui::CalcTextSize( editBuff_->c_str() ).x;
        const auto paddingX = ( bbox.GetWidth() - textWidth ) * .5f;
        const auto paddingY = ( bbox.GetHeight() - editFontSize ) * .5f;

        ImGui::PushStyleColor( ImGuiCol_Text, style()->activeStageLabelFontColor().getUInt32() );
        ImGui::PushStyleColor( ImGuiCol_TextSelectedBg, MR::Color::white().getUInt32() );
        ImGui::PushStyleColor( ImGuiCol_FrameBg, style()->buttonHighlightedColor().getUInt32() );
        ImGui::PushStyleColor( ImGuiCol_InputTextCursor, ImGui::GetStyle().Colors[ImGuiCol_Text] );
        ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, style()->activeStageLabelRounding() );
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { ( paddingX > 0 ? paddingX : 0.f ), paddingY } );

        ImGui::SetCursorScreenPos( bbox.Min );
        ImGui::SetNextItemWidth( bbox.GetWidth() );

        if ( !editBuff_ )
        {
            editBuff_->reserve( 4 );
            editBuff_ = activeStageLabel;
            ImGui::SetKeyboardFocusHere();
        }

        bool submitted = false;
        if ( ImGui::InputText(
                 "##val_stage", editBuff_->data(), 4,
                 ImGuiInputTextFlags_CallbackCharFilter | ImGuiInputTextFlags_AutoSelectAll |
                     ImGuiInputTextFlags_NoHorizontalScroll | ImGuiInputTextFlags_EnterReturnsTrue,
                 sFilterDigitsOnly ) )
        {
            submitted = true;
        }

        ImGui::PopFont();
        ImGui::PopStyleColor( 4 );
        ImGui::PopStyleVar( 2 );

        // const bool submitted = ImGui::IsItemDeactivatedAfterEdit();
        const bool deactivated = ImGui::IsItemDeactivated();

        if ( submitted )
        {
            if ( sIsStringBlank( *editBuff_ ) )
            {
                Logs::error( "No stage index input" );
            }
            else
            {
                const int editStageIndex = std::stoi( *editBuff_ );
                if ( editStageIndex == DataModel::StageController::instance().getActive().index )
                {
                    Logs::warn( "Stage {} is already active", editStageIndex );
                }
                else
                {
                    const auto res = DataModel::StageController::instance().switchTo( { editStageIndex } );
                    if ( !res )
                        Logs::error( "Can't switch to stage {}, error: {}", editStageIndex, res.error() );
                }
            }
        }
        if ( submitted || deactivated )
        {
            editBuff_.reset();
            editingStage_ = false;
        }
    }
    else
    {
        if ( !isBlocked() && !isAnimatingMode() )
        {
            const auto mousePos = ImGui::GetMousePos();
            const bool hoveredBBox = bbox.Contains( mousePos );
            if ( hoveredBBox )
            {
                drawList->AddRectFilled(
                    cursorPos, cursorPos + size,
                    ImGui::GetStyle().Colors[ImGuiCol_ButtonHovered].operator MR::Color().getUInt32(),
                    style()->activeStageLabelRounding() );

                if ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) )
                    editingStage_ = true;
            }
        }

        const auto textSize = ImGui::GetFont()->CalcTextSizeA( fontSize, FLT_MAX, 0.0f, activeStageLabel.c_str() );
        const ImVec2 textPos = cursorPos + size * .5f - textSize * .5f;
        drawList->AddText(
            ImGui::GetFont(), fontSize, textPos, style()->activeStageLabelFontColor().getUInt32(),
            activeStageLabel.c_str() );
    }

    // draw border
    drawList->AddRect(
        cursorPos, cursorPos + size, style()->activeStageLabelBorderColor().getUInt32(),
        style()->activeStageLabelRounding(), 0, borderSize );

    // Advance cursor horizontally
    ImGui::SetCursorScreenPos( cursorPos );
    ImGui::Dummy( size );

    if ( font )
        ImGui::PopFont();
};

void StagePlayerPlugin::drawPlayButton_( const ImVec2& startPos, const ImVec2& finPos )
{
    const float playButtonYPos = ( finPos.y - startPos.y - style()->playButtonSize() ) / 2;

    const MR::Vector2f playButtonRect = { style()->playButtonSize(), style()->playButtonSize() };
    const MR::Vector2f playIconSize = { style()->playButtonIconSize(), style()->playButtonIconSize() };
    const ImVec2 playButtonPadding = {
        ( style()->playButtonSize() - style()->playButtonIconSize() ) / 2,
        ( style()->playButtonSize() - style()->playButtonIconSize() ) / 2 };

    ImGui::GetStyle().FramePadding = playButtonPadding;
    ImGui::GetStyle().FrameRounding = style()->buttonPlayCornerRadius();
    ImGui::SameLine();
    ImGui::SetCursorPosY( playButtonYPos );

    if ( isPlaying() )
    {
        // stop button has inverted colors
        ImGui::PushStyleColor( ImGuiCol_Button, convertToIm( style()->buttonMarkColor() ) );
        ImGui::PushStyleColor( ImGuiCol_Text, convertToIm( style()->buttonColor() ) );

        if ( sPlayerButton( cPauseIcon, playIconSize, "##playStagesButton", playButtonRect ) )
        {
            stopPlaying();
        }
        ImGuiHelpers::setDisabledTooltipIfHovered( StageNavigation::disableReason().c_str() );
        ImGui::PopStyleColor( 2 );
    }
    else
    {
        if ( sPlayerButton( cPlayIcon, playIconSize, "##playStagesButton", playButtonRect ) )
        {
            startPlaying();
        }
        ImGuiHelpers::setDisabledTooltipIfHovered( StageNavigation::disableReason().c_str() );
    }
};

bool StagePlayerPlugin::isSafeToSwitchState_()
{
    // Workaround: If user moves or adjusts any object in some way
    // ignore shortcuts.
    if ( ImGui::IsMouseDown( ImGuiMouseButton_::ImGuiMouseButton_Left ) )
    {
        return false;
    }

    return true;
}

bool StagePlayerPlugin::canSwitchToNextStep_() const
{
    return StageNavigation::canGoNext();
}

bool StagePlayerPlugin::canSwitchToPreviousStep_() const
{
    return StageNavigation::canGoPrevious();
}

void StagePlayerPlugin::switchToNextStep_()
{
    StageNavigation::goNext();
}

void StagePlayerPlugin::switchToPreviousStep_()
{
    StageNavigation::goPrevious();
}

void StagePlayerPlugin::autoplayThreadImpl_()
{
    isPlaying_ = true;

    // The worker only keeps time: stages are read and switched on the main thread, where Save reads them as well
    autoPlayExecutor_.start(
        [this]()
        {
            MR::CommandLoop::appendCommand(
                []()
                {
                    if ( sInstance )
                        sInstance->playNextStep_();
                } );
            return isPlaying_.load();
        },
        style()->frameTimeout() );
}

void StagePlayerPlugin::playNextStep_()
{
    // A step posted before playback stopped may come after a long operation began reading the scene on its worker
    if ( !isPlaying_ || MR::ProgressBar::isOrdered() )
        return;

    auto& stages = DataModel::StageController::instance();
    auto& biteJump = VirtualBiteController::instance();
    const int activeIndex = stages.getActive().index;
    const int finalIndex = stages.getFinal().index;
    // Bite jump stage, when there is one, is the last step after final
    const bool hasBiteJumpStage = biteJump.hasBiteJumpStage();
    const bool atEnd = hasBiteJumpStage ? biteJump.isOnBiteJumpStage() : activeIndex == finalIndex;

    bool stopPlay = false;
    if ( atEnd )
    {
        (void)stages.switchTo( stages.getInitial() );
    }
    else if ( hasBiteJumpStage && activeIndex == finalIndex )
    {
        biteJump.enterBiteJumpStage();
        stopPlay = true;
    }
    else if ( canSwitchToNextStep_() )
    {
        const int indexNext = activeIndex + 1;
        (void)stages.switchTo( { indexNext } );
        stopPlay = indexNext == finalIndex && !hasBiteJumpStage;
    }
    else
    {
        stopPlay = true;
    }
    if ( stopPlay )
    {
        isPlaying_ = false;
        autoPlayExecutor_.stop();
    }
}

bool StagePlayerPlugin::isBlocked() const
{
    return !StageNavigation::isAvailable();
}

void StagePlayerPlugin::enableAnimatingMode( const bool on )
{
    stopPlaying();
    if ( const auto animationPlugin = AnimationPlugin::instance() )
        animationPlugin->enable( on );
}

bool StagePlayerPlugin::isAnimatingMode() const
{
    return StageNavigation::isAnimatingMode();
}

bool StagePlayerPlugin::isPlaying() const
{
    if ( isAnimatingMode() )
        return AnimationPlugin::instance()->isPlaying();
    return isPlaying_;
}

void StagePlayerPlugin::startPlaying()
{
    if ( isBlocked() )
        return;

    if ( isAnimatingMode() )
    {
        AnimationPlugin::instance()->start();
        return;
    }
    autoplayThreadImpl_();
}

void StagePlayerPlugin::stopPlaying()
{
    if ( isAnimatingMode() )
    {
        AnimationPlugin::instance()->stop();
        return;
    }
    if ( isPlaying_ )
    {
        isPlaying_ = false;
        autoPlayExecutor_.stop();
    }
};

void StagePlayerPlugin::switchToNextStep()
{
    if ( isSafeToSwitchState_() )
        StageNavigation::goNext();
}

void StagePlayerPlugin::switchToPreviousStep()
{
    if ( isSafeToSwitchState_() )
        StageNavigation::goPrevious();
}

void StagePlayerPlugin::switchToInitialStep()
{
    if ( isSafeToSwitchState_() )
        StageNavigation::goInitial();
}

void StagePlayerPlugin::switchToLastStep()
{
    if ( isSafeToSwitchState_() )
        StageNavigation::goFinal();
}

void StagePlayerPlugin::togglePlayPause()
{
    if ( isSafeToSwitchState_() )
    {
        if ( isPlaying() )
            stopPlaying();
        else
            startPlaying();
    }
}

void StagePlayerPlugin::setSwitchStageOnMouseRelease( bool doSwitchStageOnMouseRelease )
{
    doSwitchStageOnMouseRelease_ = doSwitchStageOnMouseRelease;
}

MRVIEWER_PLUGIN_REGISTRATION( StagePlayerPlugin );
