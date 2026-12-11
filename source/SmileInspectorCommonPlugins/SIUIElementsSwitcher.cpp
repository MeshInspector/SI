#include "ActiveJaw.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"

#include "DataModelUtils/i18n.h"

#include "Utils/FatalErrors.h"

#include "MRViewer/MRUITestEngine.h"

namespace
{

constexpr float cSegmentedSwitcherHeightUnscaled = 28.f;

// Shared drawing for the segmented switcher (Figma): rounded grey track, selected segment(s) as a
// white pill. `size` is unscaled (scaled here); width <= 0 fills the available region.
bool sDrawSegmentedControl(
    const char* strId, const std::vector<std::string>& labels, const MR::Vector2f& size,
    const std::vector<std::string>& disableReasons, const std::vector<std::string>& tooltips,
    const std::function<bool( int )>& isSelected, const std::function<bool( int )>& onClick )
{
    const int count = (int)labels.size();
    if ( count == 0 )
        return false;

    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* window = g.CurrentWindow;
    if ( !window || window->SkipItems )
        return false;
    ImDrawList* drawList = window->DrawList;

    const float scale = MR::UI::scale();

    // size is unscaled; scale is applied here. width <= 0 fills the available content region.
    const float width = ( size.x > 0.f ) ? size.x * scale : ImGui::GetContentRegionAvail().x;
    const float height = size.y * scale;

    // Colors + params from the "SegmentedSwitcher" style (SmileInspectorStyles.json); read after push.
    HelpersUI::WithStyle styleGuard( "SegmentedSwitcher" );
    const float inset = ImGui::GetStyle().FrameBorderSize; // pill inset from the track edge (scaled)
    const float rounding = ImGui::GetStyle().FrameRounding; // track/pill corner radius (scaled)
    const ImU32 colTrack = ImGui::GetColorU32( ImGuiCol_FrameBg );
    const ImU32 colPill = ImGui::GetColorU32( ImGuiCol_Button );
    const ImU32 colPillBorder = ImGui::GetColorU32( ImGuiCol_Border );
    const ImU32 colHover = ImGui::GetColorU32( ImGuiCol_ButtonHovered );
    const ImU32 colTextSelected = ImGui::GetColorU32( ImGuiCol_Text );
    const ImU32 colTextNormal = ImGui::GetColorU32( ImGuiCol_TextDisabled );
    const ImU32 colTextDisabled = ImGui::GetColorU32( ImGuiCol_TextDisabled, 0.55f );

    const ImVec2 startPos = window->DC.CursorPos;
    const ImRect bbox( startPos, addVec( startPos, { width, height } ) );

    const ImGuiID id = window->GetID( strId );
    ImGui::ItemSize( bbox );
    if ( !ImGui::ItemAdd( bbox, id ) )
        return false;

    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior( bbox, id, &hovered, &held );
    (void)held;

    const float segWidth = width / (float)count;
    auto segmentAt = [&]( float mouseX )
    {
        int s = (int)( ( mouseX - bbox.Min.x ) / segWidth );
        if ( s < 0 )
            s = 0;
        if ( s >= count )
            s = count - 1;
        return s;
    };
    auto isSegmentDisabled = [&]( int i )
    {
        return i >= 0 && i < (int)disableReasons.size() && !disableReasons[i].empty();
    };

    // track
    drawList->AddRectFilled( bbox.Min, bbox.Max, colTrack, rounding );

    // click handling (disabled segments cannot be selected)
    bool changed = false;
    if ( pressed )
    {
        const int s = segmentAt( g.IO.MousePos.x );
        if ( !isSegmentDisabled( s ) )
            changed = onClick( s );
    }

    // register each segment as a "##<label>" button so autotests can click a segment by name
    // (matches the legacy per-jaw button ids, e.g. "##Lower jaw")
    for ( int i = 0; i < count; ++i )
    {
        MR::UI::TestEngine::EntryAttributes attrs;
        if ( isSegmentDisabled( i ) )
            attrs.disabledReason = disableReasons[i];
        const std::string name = "##" + labels[i];
        if ( MR::UI::TestEngine::createButton( name, attrs ) && !isSegmentDisabled( i ) )
            changed = onClick( i ) || changed;
    }

    // selected segment(s) drawn as white pills inset within the track
    for ( int i = 0; i < count; ++i )
    {
        if ( !isSelected( i ) )
            continue;
        const ImVec2 pillMin = { bbox.Min.x + i * segWidth + inset, bbox.Min.y + inset };
        const ImVec2 pillMax = { bbox.Min.x + ( i + 1 ) * segWidth - inset, bbox.Max.y - inset };
        drawList->AddRectFilled(
            { pillMin.x, pillMin.y + scale }, { pillMax.x, pillMax.y + scale }, IM_COL32( 0, 0, 0, 18 ), rounding );
        drawList->AddRectFilled( pillMin, pillMax, colPill, rounding );
        drawList->AddRect( pillMin, pillMax, colPillBorder, rounding, 0, scale );
    }

    // hover: subtle fill on the hovered segment (skips selected and disabled)
    if ( hovered )
    {
        const int s = segmentAt( g.IO.MousePos.x );
        if ( !isSelected( s ) && !isSegmentDisabled( s ) )
        {
            const ImVec2 hMin = { bbox.Min.x + s * segWidth + inset, bbox.Min.y + inset };
            const ImVec2 hMax = { bbox.Min.x + ( s + 1 ) * segWidth - inset, bbox.Max.y - inset };
            drawList->AddRectFilled( hMin, hMax, colHover, rounding );
        }
    }

    // labels, centered per segment
    ImFont* font = ImGui::GetFont();
    const float fontSize = ImGui::GetFontSize();
    for ( int i = 0; i < count; ++i )
    {
        const ImVec2 textSize = ImGui::CalcTextSize( labels[i].c_str() );
        const ImVec2 textPos = {
            bbox.Min.x + i * segWidth + ( segWidth - textSize.x ) * 0.5f, bbox.Min.y + ( height - textSize.y ) * 0.5f };
        // Disabled wins over selected: a chosen segment that is off reads as off
        ImU32 textCol = colTextNormal;
        if ( isSegmentDisabled( i ) )
            textCol = colTextDisabled;
        else if ( isSelected( i ) )
            textCol = colTextSelected;
        drawList->AddText( font, fontSize, textPos, textCol, labels[i].c_str() );
    }

    // What the segment under the cursor is for, and the reason it is off written under it - the one
    // tooltip of ours that says both. ImGui::SetTooltip wrapped nothing and ran off the side of the screen
    if ( hovered )
    {
        const int s = segmentAt( g.IO.MousePos.x );
        const std::string segmentTooltip = s >= 0 && s < int( tooltips.size() ) ? tooltips[s] : "";
        const std::string segmentReason = isSegmentDisabled( s ) ? disableReasons[s] : "";
        ImGuiHelpers::setTooltipAndDisableReasonIfHovered( segmentTooltip.c_str(), segmentReason.c_str() );
    }

    return changed;
}

// Segment of jaw switcher: own context, so a language may shorten it where full name does not fit
std::string sJawSwitcherLabel( const ActiveJaw::Choice choice )
{
    switch ( choice )
    {
    case ActiveJaw::Choice::Upper:
        return s_tr( "Jaw switcher", "Upper jaw" );
    case ActiveJaw::Choice::Lower:
        return s_tr( "Jaw switcher", "Lower jaw" );
    case ActiveJaw::Choice::Both:
        return s_tr( "Jaw switcher", "Both jaws" );
    }
    MLHelpers::fatalError( "Unknown jaw choice" );
}

} // anonymous namespace

namespace SI::UI
{

float getSegmentedSwitcherHeightUnscaled()
{
    return cSegmentedSwitcherHeightUnscaled;
}

float segmentedSwitcherPreferredWidth( const std::vector<std::string>& labels )
{
    // Segments are equal-width, so size to the widest label plus breathing room on both sides.
    float labelMax = 0.f;
    for ( const auto& label : labels )
        labelMax = std::max( labelMax, ImGui::CalcTextSize( label.c_str() ).x );
    const float horizontalPadding = 12.f * MR::UI::scale();
    return (float)labels.size() * ( labelMax + 2.f * horizontalPadding );
}

bool modeSwitcher(
    const char* strId, const std::vector<std::string>& labels, int& value, const MR::Vector2f& size,
    const std::vector<std::string>& disableReasons /*= {}*/, const std::vector<std::string>& tooltips /*= {}*/ )
{
    return sDrawSegmentedControl(
        strId, labels, size, disableReasons, tooltips, [&]( int i ) { return i == value; },
        [&]( int s )
        {
            if ( s == value )
                return false;
            value = s;
            return true;
        } );
}

bool pushSwitcher(
    const char* strId, const std::vector<std::string>& labels, std::vector<bool>& pushed, const MR::Vector2f& size,
    const std::vector<std::string>& disableReasons /*= {}*/, const std::vector<std::string>& tooltips /*= {}*/ )
{
    pushed.resize( labels.size(), false );
    return sDrawSegmentedControl(
        strId, labels, size, disableReasons, tooltips,
        [&]( int i ) { return i >= 0 && i < (int)pushed.size() && pushed[i]; },
        [&]( int s )
        {
            pushed[s] = !pushed[s];
            return true;
        } );
}

bool jawsSwitcher(
    JawType& jawType, float heightUnscaled /*= getSegmentedSwitcherHeightUnscaled()*/,
    const std::function<void( const JawType jawType )> onSelectCallback /*= nullptr*/,
    const std::function<void( const JawType jawType )> onUnselectCallback /*= nullptr*/ )
{
    // Thin adapter over the universal modeSwitcher (single drawing point). Width grows with the
    // container but never below the label-fit width; modeSwitcher takes unscaled size, so /scale here.
    const float widthUnscaled =
        std::max( ImGui::GetContentRegionAvail().x, jawsSwitcherPreferredWidth() ) / MR::UI::scale();

    int value = static_cast<int>( jawType );
    const int oldValue = value;
    // Index-aligned with JawType: 0 = Upper jaw, 1 = Lower jaw.
    const std::vector<std::string> labels{
        sJawSwitcherLabel( ActiveJaw::Choice::Upper ), sJawSwitcherLabel( ActiveJaw::Choice::Lower ) };

    const bool changed = modeSwitcher( "##SelectJaws", labels, value, { widthUnscaled, heightUnscaled } );
    if ( changed )
    {
        jawType = static_cast<JawType>( value );
        if ( onUnselectCallback )
            onUnselectCallback( static_cast<JawType>( oldValue ) );
        if ( onSelectCallback )
            onSelectCallback( jawType );
    }

    return changed;
}

float jawsSwitcherPreferredWidth()
{
    return segmentedSwitcherPreferredWidth(
        { sJawSwitcherLabel( ActiveJaw::Choice::Upper ), sJawSwitcherLabel( ActiveJaw::Choice::Lower ) } );
}

std::string jawChoiceName( const ActiveJaw::Choice choice )
{
    switch ( choice )
    {
    case ActiveJaw::Choice::Upper:
        return s_tr( "Upper jaw" );
    case ActiveJaw::Choice::Lower:
        return s_tr( "Lower jaw" );
    case ActiveJaw::Choice::Both:
        return s_tr( "Both jaws" );
    }
    MLHelpers::fatalError( "Unknown jaw choice" );
}

bool jawChoiceSwitcher(
    ActiveJaw::Choice& choice, float heightUnscaled /*= getSegmentedSwitcherHeightUnscaled()*/,
    const std::string& tooltip /*= {}*/, const bool liveOnly /*= false*/ )
{
    const float widthUnscaled =
        std::max( ImGui::GetContentRegionAvail().x, jawChoiceSwitcherPreferredWidth() ) / MR::UI::scale();

    const auto jaws = DataModel::getActiveJawTypes();
    const bool upper = std::find( jaws.begin(), jaws.end(), JawType::Upper ) != jaws.end();
    const bool lower = std::find( jaws.begin(), jaws.end(), JawType::Lower ) != jaws.end();

    // Index-aligned with ActiveJaw::Choice: 0 = Upper jaw, 1 = Lower jaw, 2 = Both jaws.
    const std::vector<std::string> labels{
        sJawSwitcherLabel( ActiveJaw::Choice::Upper ), sJawSwitcherLabel( ActiveJaw::Choice::Lower ),
        sJawSwitcherLabel( ActiveJaw::Choice::Both ) };
    // A setup of one jaw says so on every segment it disables; the others name what is missing
    const std::string missingJaw = ActiveJaw::missingJawReason();
    std::string bothDisableReason;
    if ( !missingJaw.empty() )
        bothDisableReason = missingJaw;
    else if ( !upper || !lower )
        bothDisableReason = s_tr( "Both jaws have to exist." );
    else if ( !ActiveJaw::bothAllowed() )
        bothDisableReason = s_tr( "An active tool works on one jaw." );
    std::vector<std::string> disableReasons{
        upper ? std::string{} : ( missingJaw.empty() ? s_tr( "Upper jaw has to exist." ) : missingJaw ),
        lower ? std::string{} : ( missingJaw.empty() ? s_tr( "Lower jaw has to exist." ) : missingJaw ),
        bothDisableReason };
    // A tool that holds the choice leaves the chosen segment live and disables the others
    if ( const auto heldReason = ActiveJaw::switchingDisabledReason(); !heldReason.empty() )
    {
        for ( int i = 0; i < int( disableReasons.size() ); ++i )
            if ( i != int( choice ) && disableReasons[i].empty() )
                disableReasons[i] = heldReason;
    }

    if ( liveOnly )
    {
        // only segments that can be pressed, and nothing when there is no choice left to make
        std::vector<int> live;
        std::vector<std::string> liveLabels;
        for ( int i = 0; i < int( labels.size() ); ++i )
        {
            if ( !disableReasons[i].empty() )
                continue;
            live.push_back( i );
            liveLabels.push_back( labels[i] );
        }
        if ( live.size() < 2 )
            return false;

        const std::vector<std::string> liveTooltips =
            tooltip.empty() ? std::vector<std::string>{} : std::vector<std::string>( live.size(), tooltip );
        // choice that is not live leaves no segment on
        const auto chosen = std::find( live.begin(), live.end(), static_cast<int>( choice ) );
        int liveValue = chosen == live.end() ? -1 : int( chosen - live.begin() );
        if ( !modeSwitcher(
                 "##SelectJawChoice", liveLabels, liveValue, { widthUnscaled, heightUnscaled }, {}, liveTooltips ) )
            return false;
        choice = static_cast<ActiveJaw::Choice>( live[liveValue] );
        return true;
    }

    const std::vector<std::string> tooltips =
        tooltip.empty() ? std::vector<std::string>{} : std::vector<std::string>( labels.size(), tooltip );

    int value = static_cast<int>( choice );
    if ( !modeSwitcher(
             "##SelectJawChoice", labels, value, { widthUnscaled, heightUnscaled }, disableReasons, tooltips ) )
        return false;
    choice = static_cast<ActiveJaw::Choice>( value );
    return true;
}

float jawChoiceSwitcherPreferredWidth()
{
    return segmentedSwitcherPreferredWidth(
        { sJawSwitcherLabel( ActiveJaw::Choice::Upper ), sJawSwitcherLabel( ActiveJaw::Choice::Lower ),
          sJawSwitcherLabel( ActiveJaw::Choice::Both ) } );
}

} // namespace SI::UI
