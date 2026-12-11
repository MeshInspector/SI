#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIStyleGuards.h"

#include "MRViewer/MRColorTheme.h"
#include "MRViewer/MRUITestEngine.h"

namespace
{

bool sImGuiSlider( const char* label, float& v, float min, float max, const char* format, ImGuiSliderFlags flags )
{
    return ImGui::SliderFloat( label, &v, min, max, format, flags );
}

bool sImGuiSlider( const char* label, int& v, int min, int max, const char* format, ImGuiSliderFlags flags )
{
    return ImGui::SliderInt( label, &v, min, max, format, flags );
}

// The track of a slider, which ImGui draws in one stroke with the grab and the value: drawn here, and
// left transparent there, so that the plate and the texts can take their place in the order.
void sDrawSliderTrack( const ImVec2& framePos, const ImVec2& frameSize )
{
    ImGui::GetWindowDrawList()->AddRectFilled(
        framePos, { framePos.x + frameSize.x, framePos.y + frameSize.y }, ImGui::GetColorU32( ImGuiCol_FrameBg ),
        ImGui::GetStyle().FrameRounding );
}

// Over the grab: the plate, which is translucent and lets the grab show through it muted, then the value
// on it, then the caption beside the slider - the two texts ImGui would have drawn.
void sDrawSliderText( const char* label, const char* printed, const ImVec2& framePos, const ImVec2& frameSize )
{
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImU32 textColor = ImGui::GetColorU32( ImGuiCol_Text );

    const ImVec2 textSize = ImGui::CalcTextSize( printed );
    const ImVec2 center = { framePos.x + frameSize.x * 0.5f, framePos.y + frameSize.y * 0.5f };

    // the plate: 4px beside the value and 2px above and below it, rounded by 6
    if ( *printed ) // a caller that asks for no value at all wants no plate either
    {
        const ImVec2 plateHalf = {
            textSize.x * 0.5f + scaleScreenPoint( 4.f ), textSize.y * 0.5f + scaleScreenPoint( 2.f ) };
        drawList->AddRectFilled(
            { center.x - plateHalf.x, center.y - plateHalf.y }, { center.x + plateHalf.x, center.y + plateHalf.y },
            MR::ColorTheme::getRibbonColor( MR::ColorTheme::RibbonColorsType::TextContrastBackground ).getUInt32(),
            scaleScreenPoint( 6.f ) );
    }
    drawList->AddText( { center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f }, textColor, printed );

    const std::string_view whole( label );
    const std::string caption( whole.substr( 0, std::min( whole.find( "##" ), whole.size() ) ) );
    if ( !caption.empty() )
    {
        // the caption is smaller and quieter than the value, and GetColorU32 dims it with the rest when
        // the slider is switched off
        const float fontSize = scaleScreenPoint( SI::UI::cLabelFontSize );
        const ImU32 labelColor = ImGui::GetColorU32( SI::UI::styleColor( SI::UI::cSliderStyle, "LabelColor" ) );
        drawList->AddText(
            ImGui::GetFont(), fontSize,
            { framePos.x + frameSize.x + style.ItemInnerSpacing.x, framePos.y + ( frameSize.y - fontSize ) * 0.5f },
            labelColor, caption.c_str() );
    }
}

// Both sliders differ in the type alone; the test engine and the log are the same for them.
template <typename T>
bool sSlider(
    const char* label, T& value, const T min, const T max, const char* format, ImGuiSliderFlags flags,
    const std::optional<float> height )
{
    // ImGui repaints the grab only while it is dragged; the design repaints it under the mouse as well
    // and paints one that cannot be dragged rather than fading it, so each state is a style of its own.
    const bool switchedOff = ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled;
    const bool hovered = !switchedOff && ImGui::GetHoveredID() == ImGui::GetID( label );
    HelpersUI::WithStyle styleGuard(
        switchedOff   ? SI::UI::cSliderDisabledStyle
            : hovered ? SI::UI::cSliderHoveredStyle
                      : SI::UI::cSliderStyle );

    if ( height )
    {
        const float padY = std::max( 0.f, ( scaleScreenPoint( *height ) - ImGui::GetFontSize() ) * 0.5f );
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { ImGui::GetStyle().FramePadding.x, padY } );
    }

    // Where ImGui will put the frame, kept before the call: the item rect afterwards holds the label too.
    const ImVec2 framePos = ImGui::GetCursorScreenPos();
    const ImVec2 frameSize = { ImGui::CalcItemWidth(), ImGui::GetFrameHeight() };
    const bool typing = ImGui::TempInputIsActive( ImGui::GetID( label ) );

    // The order the design asks for is the track, then the plate, then the grab, then the value - which
    // ImGui cannot give, drawing all four itself. So it is left with the grab alone, in nothing.
    char printed[64];
    ImFormatString( printed, IM_ARRAYSIZE( printed ), format, value );
    if ( !typing )
    {
        sDrawSliderTrack( framePos, frameSize );
        ImGui::PushStyleColor( ImGuiCol_Text, 0 );
        ImGui::PushStyleColor( ImGuiCol_FrameBg, 0 );
        ImGui::PushStyleColor( ImGuiCol_FrameBgHovered, 0 );
        ImGui::PushStyleColor( ImGuiCol_FrameBgActive, 0 );
    }
    bool changed = sImGuiSlider( label, value, min, max, format, flags );
    if ( !typing )
    {
        ImGui::PopStyleColor( 4 );
        sDrawSliderText( label, printed, framePos, frameSize );
    }
    if ( height )
        ImGui::PopStyleVar();

    if ( const auto fromTest = MR::UI::TestEngine::createValue( label, value, min, max ) )
    {
        value = *fromTest;
        MR::UI::detail::markItemEdited( ImGui::GetItemID() );
        changed = true;
    }

    if ( ImGui::IsItemDeactivatedAfterEdit() )
        Logs::info( "Slider `{}` set to {}", label, value );
    return changed;
}

// The range slider of both types: an int one moves by whole steps and has a grab a step wide, as ImGui's int slider
// does; a float one moves freely and keeps the grab at the style's minimum
template <typename T>
bool sRangeSlider(
    const char* label, T& from, T& to, const T min, const T max, const char* format, const std::optional<float> height )
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if ( window->SkipItems )
        return false;

    // the states of slider(): its style under the mouse and while dragged, another one switched off
    const ImGuiID id = ImGui::GetID( label );
    const bool switchedOff = ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled;
    const bool live = !switchedOff && ( ImGui::GetHoveredID() == id || ImGui::GetActiveID() == id );
    const char* styleName = switchedOff ? SI::UI::cSliderDisabledStyle
        : live                          ? SI::UI::cSliderHoveredStyle
                                        : SI::UI::cSliderStyle;
    HelpersUI::WithStyle styleGuard( styleName );
    if ( height )
    {
        const float padY = std::max( 0.f, ( scaleScreenPoint( *height ) - ImGui::GetFontSize() ) * 0.5f );
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { ImGui::GetStyle().FramePadding.x, padY } );
    }
    MR_FINALLY
    {
        if ( height )
            ImGui::PopStyleVar();
    };

    // laid out as ImGui lays out its slider: the frame is the item, the caption right of it takes room in the row
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 framePos = ImGui::GetCursorScreenPos();
    const ImVec2 frameSize = { ImGui::CalcItemWidth(), ImGui::GetFrameHeight() };
    const ImRect frameBb( framePos, { framePos.x + frameSize.x, framePos.y + frameSize.y } );
    const float captionWidth = ImGui::CalcTextSize( label, nullptr, true ).x;
    const ImRect totalBb(
        frameBb.Min,
        { frameBb.Max.x + ( captionWidth > 0.f ? style.ItemInnerSpacing.x + captionWidth : 0.f ), frameBb.Max.y } );
    ImGui::ItemSize( totalBb, style.FramePadding.y );
    if ( !ImGui::ItemAdd( frameBb, id ) )
        return false;

    bool hovered = false;
    bool held = false;
    ImGui::ButtonBehavior( frameBb, id, &hovered, &held );

    constexpr bool isInt = std::is_integral_v<T>;
    constexpr float cGrabPadding = 2.f;
    const float range = std::max( 0.f, float( max - min ) );
    const float sliderWidth = frameSize.x - 2.f * cGrabPadding;
    const float grabWidth = std::min(
        isInt ? std::max( sliderWidth / ( range + 1.f ), style.GrabMinSize ) : style.GrabMinSize,
        std::max( sliderWidth, 0.f ) );
    const float usable = sliderWidth - grabWidth;
    const float firstCentre = frameBb.Min.x + cGrabPadding + grabWidth * 0.5f;
    const auto toX = [&]( const T v )
    {
        return firstCentre + ( range > 0.f ? float( v - min ) / range * usable : 0.f );
    };
    const auto toValue = [&]( const float x ) -> T
    {
        const float t = usable > 0.f ? std::clamp( ( x - firstCentre ) / usable, 0.f, 1.f ) : 0.f;
        if constexpr ( isInt )
        {
            return min + T( std::lround( t * range ) );
        }
        else
        {
            // rounded to what the format shows, as ImGui's own slider rounds: "%.0f" keeps whole degrees
            char printed[64];
            ImFormatString( printed, IM_ARRAYSIZE( printed ), format, min + T( t * range ) );
            return std::clamp( T( std::atof( printed ) ), min, max );
        }
    };

    T shownFrom = std::clamp( from, min, max );
    T shownTo = std::clamp( to, shownFrom, max );

    // Which grab the press took, kept while it is held: the nearer one, and of two in one place the one on the side
    // the mouse went to - the end to the right, the start to the left
    int& draggedGrab = *ImGui::GetStateStorage()->GetIntRef( id, 0 );
    const float mouseX = ImGui::GetIO().MousePos.x;
    if ( ImGui::IsItemActivated() )
    {
        const float toFrom = std::abs( mouseX - toX( shownFrom ) );
        const float toTo = std::abs( mouseX - toX( shownTo ) );
        draggedGrab = toTo < toFrom || ( toTo == toFrom && mouseX > toX( shownTo ) ) ? 2 : 1;
    }

    bool changed = false;
    if ( held && ImGui::IsItemActive() )
    {
        // a grab stops at the other one rather than passing it
        const T value = toValue( mouseX );
        if ( draggedGrab == 1 )
            shownFrom = std::min( value, shownTo );
        else
            shownTo = std::max( value, shownFrom );
        if ( shownFrom != from || shownTo != to )
        {
            from = shownFrom;
            to = shownTo;
            MR::UI::detail::markItemEdited( id );
            changed = true;
        }
    }

    // Each end a value of the test engine of its own, as each of the two sliders this one replaces was; an end set
    // there stops at the other one as a grab does
    const std::string fromName = std::string( label ) + " (from)";
    const std::string toName = std::string( label ) + " (to)";
    if ( const auto fromTest = MR::UI::TestEngine::createValue( fromName.c_str(), shownFrom, min, max ) )
    {
        from = shownFrom = std::min( T( *fromTest ), shownTo );
        MR::UI::detail::markItemEdited( id );
        changed = true;
    }
    if ( const auto toTest = MR::UI::TestEngine::createValue( toName.c_str(), shownTo, min, max ) )
    {
        to = shownTo = std::max( T( *toTest ), shownFrom );
        MR::UI::detail::markItemEdited( id );
        changed = true;
    }

    // the track with the frame ImGui gives its own slider - the border of the style, FrameBorderSize wide - then the
    // span between the grabs, the grabs, then the value and the caption as slider() writes them
    sDrawSliderTrack( framePos, frameSize );
    ImGui::RenderFrameBorder( frameBb.Min, frameBb.Max, style.FrameRounding );
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const float grabTop = frameBb.Min.y + cGrabPadding;
    const float grabBottom = frameBb.Max.y - cGrabPadding;
    drawList->AddRectFilled(
        { toX( shownFrom ), grabTop }, { toX( shownTo ), grabBottom },
        SI::UI::styleColor( styleName, "RangeColor" ).getUInt32() );
    for ( const int grab : { 1, 2 } )
    {
        const float centre = toX( grab == 1 ? shownFrom : shownTo );
        const bool active = ImGui::IsItemActive() && draggedGrab == grab;
        drawList->AddRectFilled(
            { centre - grabWidth * 0.5f, grabTop }, { centre + grabWidth * 0.5f, grabBottom },
            ImGui::GetColorU32( active ? ImGuiCol_SliderGrabActive : ImGuiCol_SliderGrab ), style.GrabRounding );
    }
    char fromText[32];
    char toText[32];
    ImFormatString( fromText, IM_ARRAYSIZE( fromText ), format, shownFrom );
    ImFormatString( toText, IM_ARRAYSIZE( toText ), format, shownTo );
    const std::string printed = std::string( fromText ) + "-" + toText;
    sDrawSliderText( label, printed.c_str(), framePos, frameSize );

    if ( ImGui::IsItemDeactivatedAfterEdit() )
        Logs::info( "Range slider `{}` set to {}-{}", label, from, to );
    return changed;
}

} // anonymous namespace

namespace SI::UI
{

bool slider(
    const char* label, float& value, const float min, const float max, const char* format, const ImGuiSliderFlags flags,
    const std::optional<float> height )
{
    return sSlider( label, value, min, max, format, flags, height );
}

bool slider(
    const char* label, int& value, const int min, const int max, const char* format, const ImGuiSliderFlags flags,
    const std::optional<float> height )
{
    return sSlider( label, value, min, max, format, flags, height );
}

bool angleSlider(
    const char* label, float& radians, const float minRadians, const float maxRadians, const char* format,
    const std::optional<float> height )
{
    constexpr float cDegreesPerRadian = 180.f / MR::PI_F;
    float degrees = radians * cDegreesPerRadian;
    if ( !slider(
             label, degrees, minRadians * cDegreesPerRadian, maxRadians * cDegreesPerRadian, format,
             ImGuiSliderFlags_AlwaysClamp, height ) )
        return false;
    radians = degrees / cDegreesPerRadian;
    return true;
}

bool rangeSlider(
    const char* label, int& from, int& to, const int min, const int max, const std::optional<float> height )
{
    return sRangeSlider( label, from, to, min, max, "%d", height );
}

bool rangeSlider(
    const char* label, float& from, float& to, const float min, const float max, const char* format,
    const std::optional<float> height )
{
    return sRangeSlider( label, from, to, min, max, format, height );
}

float sliderCaptionWidth( const char* label )
{
    const std::string_view whole( label );
    const std::string caption( whole.substr( 0, std::min( whole.find( "##" ), whole.size() ) ) );
    if ( caption.empty() )
        return 0.f;
    // What ImGui reserves for the caption beside the slider, not what is drawn there: the slider lays the caption out
    // in the font of its own style, though sDrawSliderText writes it smaller. Measured smaller, the slider would run
    // past the right edge by the difference
    const HelpersUI::WithStyle sliderStyle( SI::UI::cSliderStyle );
    return ImGui::CalcTextSize( caption.c_str() ).x + ImGui::GetStyle().ItemInnerSpacing.x;
}

float sliderCaptionWidth( const std::vector<std::string>& labels )
{
    float widest = 0.f;
    for ( const auto& label : labels )
        widest = std::max( widest, sliderCaptionWidth( label.c_str() ) );
    return widest;
}

bool drag(
    const char* label, float& value, const float speed, const float min, const float max, const char* format,
    const std::optional<float> height )
{
    // The field answers the mouse as the slider does with its grab: ImGui has no hovered state of its frame to style,
    // so a look of its own is picked under the mouse and while it is dragged or typed into, from the frame before
    const bool switchedOff = ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled;
    const ImGuiID id = ImGui::GetID( label );
    const bool live = !switchedOff && ( ImGui::GetHoveredID() == id || ImGui::GetActiveID() == id );
    HelpersUI::WithStyle styleGuard(
        switchedOff ? SI::UI::cSliderDisabledStyle
            : live  ? SI::UI::cDragHoveredStyle
                    : SI::UI::cSliderStyle );

    if ( height )
    {
        const float padY = std::max( 0.f, ( scaleScreenPoint( *height ) - ImGui::GetFontSize() ) * 0.5f );
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { ImGui::GetStyle().FramePadding.x, padY } );
    }
    // Bounds of 0 and 0 mean none, as for ImGui's own drag: AlwaysClamp holds ClampZeroRange, which would pin the value
    // to zero instead, so it is left out for them. Any other bounds clamp, two equal ones as well
    const bool bounded = !( min == 0.f && max == 0.f );
    bool changed = ImGui::DragFloat(
        label, &value, speed, min, max, format, bounded ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None );
    if ( height )
        ImGui::PopStyleVar();

    // The arrows left and right say it is dragged across; while typed into, ImGui keeps the cursor of the text
    if ( !switchedOff && ( ImGui::IsItemHovered() || ImGui::IsItemActive() ) && !ImGui::TempInputIsActive( id ) )
        ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeEW );

    if ( const auto fromTest =
             MR::UI::TestEngine::createValue( label, value, bounded ? min : -FLT_MAX, bounded ? max : FLT_MAX ) )
    {
        value = *fromTest;
        MR::UI::detail::markItemEdited( ImGui::GetItemID() );
        changed = true;
    }
    if ( ImGui::IsItemDeactivatedAfterEdit() )
        Logs::info( "Drag `{}` set to {}", label, value );
    return changed;
}

} // namespace SI::UI
