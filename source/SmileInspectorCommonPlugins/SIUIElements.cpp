#include "SIUIElements.h"

#include "SmileInspectorPluginsUtils.h"
#include "UIStyleGuards.h"
#include "UIStyleManager.h"
#include "UIUtils.h"

#include "DataModelUtils/i18n.h"

#include "MRViewer/MRI18n.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRLocale.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonFontHolder.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRUITestEngine.h"
#include "MRViewer/MRViewerInstance.h"

#include <deque>

namespace
{

// A dialog table being drawn now: plate under it in screen coordinates { minX, minY, maxX, maxY },
// and the scrollbar of the design, held pushed until the table is closed
struct DialogTablePlate
{
    ImVec4 rect;
    HelpersUI::WithStyle scrollbarStyle{ SI::UI::cDialogScrollbarStyle };
};

// deque and not vector: a guard is pushed where it is built and must not be moved afterwards
std::deque<DialogTablePlate> sDialogTablePlates;

// The mark beside the name of a dialog (cHelpIcon) is centred in a box of its own size
constexpr float cInfoImageSize = 16.f;
// It is an image and not a button, so nothing pushes a style for it: the two colours are read
constexpr char cDialogInfoIconStyle[] = "DialogInfoIcon";

// Unscaled px the tooltip of a hand-drawn ribbon button wraps at, the same value the ribbon uses for its buttons
constexpr float cRibbonItemTooltipMaxWidth = 400.f;

// Proportions of an svg of the resources, or nothing when it is not there; the document is cached,
// so asking every frame costs a lookup
std::optional<ImVec2> sSvgNativeSize( const char* iconFile )
{
    const auto native = ImGuiHelpers::getSVGNativeSize( ImGuiHelpers::getSvgFileByNameFromResource( iconFile ) );
    if ( !native || native->x <= 0.f || native->y <= 0.f )
        return {};
    return native;
}

// Native proportions of svg from resources, or square of given size when it has none
ImVec2 sIconNativeSize( const std::string& iconFile, const float squareFallback )
{
    return ImGuiHelpers::getSVGNativeSize( ImGuiHelpers::getSvgFileByNameFromResource( iconFile ) )
        .value_or( ImVec2( squareFallback, squareFallback ) );
}

// An element whose label is hidden from ImGui is hidden from the test engine as well, since
// MR::UI::* names its entry after the label it is handed. True when a scenario wrote `name`
bool sChoiceOverriddenByTest(
    const std::string& name, int* value, const std::vector<std::string>& options, const std::string& defaultText )
{
    const size_t current = value ? size_t( *value ) : options.size();
    const auto written = MR::UI::TestEngine::createValue(
        name, current < options.size() ? options[current] : defaultText, true, options );
    if ( !written || !value )
        return false;

    const auto chosen = std::ranges::find( options, *written );
    if ( chosen == options.end() )
        return false;

    *value = int( chosen - options.begin() );
    return true;
}

// not for main header of the entire dialog !!
#define PLUGIN_DIALOG_INNER_COLLAPSING_HEADER_STYLE_GUARD \
    HelpersUI::WithStyle styleGuard( "DialogInnerCollapsingHeader" );

#define INFO_TOOLTIP_STYLE_GUARD HelpersUI::WithStyle styleGuard( "InfoTooltip" );

constexpr char cComboBoxStyle[] = "ComboBox";
#define COMBOBOX_STYLE_GUARD HelpersUI::WithStyle styleGuard( cComboBoxStyle );

// Indent of CollapsingBlock body and gap under it, from config, in scaled pixels
float sCollapsingBlockIndent()
{
    return MLHelpers::getConfig<float, "technical.UI.CollapsingBlock.IndentPx">() * MR::UI::scale();
}

float sCollapsingBlockBottomPadding()
{
    return MLHelpers::getConfig<float, "technical.UI.CollapsingBlock.BottomPaddingPx">() * MR::UI::scale();
}

// Line down left of open block, from first row of body to last
void sDrawCollapsingBlockBar( const float screenX, const float startScreenY, const float endScreenY )
{
    if ( ImDrawList* drawList = ImGui::GetWindowDrawList() )
        drawList->AddLine(
            { screenX, startScreenY }, { screenX, endScreenY }, ImGui::GetColorU32( ImGuiCol_Separator ), 1.f );
}

// The style of a tick control by its state, shared by a checkbox and a radio button.
// The tick of a ticked box: two straight strokes, the short one and the long one, meeting at a sharp
// corner below and ending in a half-circle each. In fractions of the box, taken off the design.
void sDrawCheckMark( const ImVec2& boxPos, const float side, const ImU32 color )
{
    const auto at = [&]( const float x, const float y )
    {
        return ImVec2{ boxPos.x + side * x, boxPos.y + side * y };
    };
    const ImVec2 stroke[] = { at( 0.22f, 0.52f ), at( 0.42f, 0.72f ), at( 0.78f, 0.28f ) };
    const float thickness = side * 0.13f;

    // the polyline for the corner, which it mitres, and a disc for each end, which it leaves square
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddPolyline( stroke, IM_ARRAYSIZE( stroke ), color, ImDrawFlags_None, thickness );
    drawList->AddCircleFilled( stroke[0], thickness * 0.5f, color );
    drawList->AddCircleFilled( stroke[2], thickness * 0.5f, color );
}

const char* sTickStyle( const bool marked, const bool round = false )
{
    const bool switchedOff = ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled;
    if ( !marked )
        return switchedOff ? SI::UI::cCheckboxDisabledStyle : SI::UI::cCheckboxStyle;
    if ( round )
        return switchedOff ? SI::UI::cRadioButtonCheckedDisabledStyle : SI::UI::cRadioButtonCheckedStyle;
    return switchedOff ? SI::UI::cCheckboxCheckedDisabledStyle : SI::UI::cCheckboxCheckedStyle;
}

// Keep the render loop spinning while loading, plus two extra frames after Loaded so the
// combo popup picks up its auto-resize (it lags by one frame and would otherwise clip the
// just-populated items until the next input).
void sPumpFrameIfLoading( const SI::UI::AsyncLoad& load )
{
    if ( load.state != SI::UI::AsyncLoadState::Loaded )
        MR::incrementForceRedrawFrames( 2 );
}

// Dashes from a to b: dashLen drawn, gapLen skipped, last dash cut at b
void sDashedLine(
    ImDrawList* drawList, const ImVec2& a, const ImVec2& b, const unsigned int color, const float thickness,
    const float dashLen, const float gapLen )
{
    ImVec2 dir = { b.x - a.x, b.y - a.y };
    const float len = std::sqrt( dir.x * dir.x + dir.y * dir.y );
    if ( len <= 0.f )
        return;
    dir.x /= len;
    dir.y /= len;

    float t = 0.f;
    while ( t < len )
    {
        const float t2 = std::min( t + dashLen, len );
        drawList->AddLine(
            { a.x + dir.x * t, a.y + dir.y * t }, { a.x + dir.x * t2, a.y + dir.y * t2 }, color, thickness );
        t = t2 + gapLen;
    }
}

// What a note plate is made of: the mark, the count in bold and the rest of the line, measured under the
// style of the plate, which the caller has pushed
struct NotePlateParts
{
    float width = 0.f;
    float height = 0.f;
    float iconWidth = 0.f;
    float iconHeight = 0.f;
};

NotePlateParts sNotePlateParts(
    const std::string& iconFile, const std::string& prefix, const std::string& count, const std::string& text )
{
    const float scale = MR::UI::scale();
    const ImVec2 nativeSize = sIconNativeSize( iconFile, SI::UI::cNotePlateIconHeightUnscaled );
    const float iconHeight = std::round( SI::UI::cNotePlateIconHeightUnscaled * scale );
    const float iconWidth = std::round( iconHeight * nativeSize.x / nativeSize.y );

    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    float width = iconWidth + gap + ImGui::CalcTextSize( text.c_str() ).x;
    float height = std::max( iconHeight, ImGui::GetTextLineHeight() );
    if ( !prefix.empty() )
        width += ImGui::CalcTextSize( prefix.c_str() ).x + gap;
    if ( !count.empty() )
    {
        HelpersUI::WithStyle countStyle( SI::UI::cPanelNoteAccentStyle );
        width += ImGui::CalcTextSize( count.c_str() ).x + gap;
        height = std::max( height, ImGui::GetTextLineHeight() );
    }
    return { width, height, iconWidth, iconHeight };
}

// What a tab is padded by to reach the height of the design, ImGui having none for a tab of its own.
// BeginTabBar measures the bar by it too, so both of our calls push it, not just the one drawing a tab
float sDialogTabsFramePaddingY()
{
    return std::max( 0.f, ( scaleScreenPoint( SI::UI::cDialogTabsHeightUnscaled ) - ImGui::GetFontSize() ) * 0.5f );
}

// The widest padding, down to the smallest one allowed, at which every caption fits the bar. Measured
// under the style of the tabs, which the caller has pushed
float sDialogTabsFittingPaddingX( const std::vector<std::string>& labels )
{
    const float designPadding = ImGui::GetStyle().FramePadding.x;
    if ( labels.empty() )
        return designPadding;

    float captions = 0.f;
    for ( const auto& label : labels )
        captions += ImGui::CalcTextSize( label.c_str(), nullptr, true ).x;

    const float count = float( labels.size() );
    const float between = ImGui::GetStyle().ItemInnerSpacing.x * ( count - 1.f );
    // TabItemCalcSize gives every tab a pixel beyond its padding: a bar fitted without those runs that
    // many pixels over, and ImGui answers by taking three letters off the longest caption for an ellipsis
    const float room = ImGui::GetContentRegionAvail().x - captions - between - count;
    return std::clamp(
        room / ( 2.f * count ), scaleScreenPoint( SI::UI::cDialogTabsMinPaddingXUnscaled ), designPadding );
}

// What a dialog of tabs is as tall as. The first tab of the bar is drawn at its own height; the tabs after it share
// one, the tallest of them shown since the dialog opened and never less than the first, so switching among them
// moves nothing under the bar
struct TabBarHeights
{
    float baseHeight = 0.f;
    float otherTabsHeight = 0.f;
    // How many tabs the bar has begun this frame, the first of them being the one measured
    int tabIndex = 0;
    // The opening of its window the heights were taken in: the frame it appeared on
    int openedFrame = -1;
};

std::unordered_map<ImGuiID, TabBarHeights> sTabBarHeights;
// The opening of each window, a dialog, its bars are in: a bar drawn later in that opening - one in a tab of another,
// not drawn the frame the window appeared - still knows the heights it keeps were taken in an earlier one
struct WindowOpening
{
    // The frame it is counted from
    int openedFrame = -1;
    // The last frame a bar of the window was drawn on
    int seenFrame = -1;
};
std::unordered_map<ImGuiID, WindowOpening> sWindowOpenings;
// A bar being drawn: what its tabs keep beside their captions - the padding of the design, or less where
// beginTabBar was told the captions and they do not fit the bar at it - and the tab of it open now
struct TabBarState
{
    ImGuiID id = 0;
    float framePaddingX = 0.f;
    // The tab being drawn now: which one of the bar it is and where its content began
    int openTabIndex = -1;
    float openTabTop = 0.f;
};

// The bars being drawn now, the innermost last - a dialog may hold a bar inside a tab of another, and
// each keeps its own padding and open tab, so an inner bar leaves the outer one as it found it
std::vector<TabBarState> sTabBarStack;

} // namespace

namespace SI::UI
{

bool quickAccessIconButton(
    const std::string& iconFile, const MR::Vector2f& buttonSize, const char* id, const bool enabled /*= true*/,
    const std::string& styleName /*= {}*/, const ImDrawFlags corners /*= ImDrawFlags_RoundCornersAll*/,
    const bool active /*= false*/ )
{
    // The icon keeps the proportions of its file - the jaws of the Active Jaw button share one canvas
    // with its margins, and cropping any of them would move the drawing inside the button
    const ImVec2 nativeSize = sIconNativeSize( iconFile, buttonSize.y );
    const float scaling = MR::UI::scale();

    int colorCount = 0;
    if ( const auto ribbonMenu = MR::getViewerInstance().getMenuPluginAs<MR::RibbonMenu>() )
        colorCount = ribbonMenu->getRibbonButtonDrawer().pushRibbonButtonColors(
            enabled, active, false, MR::DrawButtonParams::RootType::Toolbar );

    bool pressed = false;
    {
        // Over the palette, so that a ground of its own outlives the one the ribbon would give it
        HelpersUI::WithStyle buttonStyle( styleName );

        // ImGui rounds every corner of a button, so a button rounded on some of them draws its ground
        // itself, under the icon, and the button it lays out is left without one
        const bool ownGround = corners != ImDrawFlags_RoundCornersAll;
        ImDrawList* const drawList = ImGui::GetWindowDrawList();
        ImVec4 groundColors[3];
        if ( ownGround )
        {
            int i = 0;
            for ( const ImGuiCol col : { ImGuiCol_Button, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive } )
            {
                groundColors[i++] = ImGui::GetStyleColorVec4( col );
                ImGui::PushStyleColor( col, ImVec4( 0.f, 0.f, 0.f, 0.f ) );
            }
            drawList->ChannelsSplit( 2 );
            drawList->ChannelsSetCurrent( 1 );
        }

        // Disabled by hand: given a reason, the helper would draw a tooltip of its own instead of the ribbon's.
        // So it is told the icon colour too - the disabled text, the helper fading it as BeginDisabled does
        // Lit, it takes the text colour of a lit button as well, the white the ribbon draws the icon of its
        // neighbours in. Otherwise the svg keeps its own colours: the jaws of Active Jaw have several
        std::optional<MR::Color> iconColor;
        if ( !enabled || active )
        {
            const ImVec4& text = ImGui::GetStyleColorVec4( ImGuiCol_Text );
            iconColor = MR::Color( text.x, text.y, text.z, text.w );
        }
        if ( !enabled )
            ImGui::BeginDisabled();
        pressed = ImGuiHelpers::buttonIconicSvg(
            iconFile, { nativeSize.x * scaling, nativeSize.y * scaling }, id, buttonSize, nullptr, nullptr, {},
            ImGuiHelpers::IconVAlign::Center, ImGuiKey_None, false, iconColor );

        if ( ownGround )
        {
            const int state = ImGui::IsItemActive() ? 2 : ImGui::IsItemHovered() ? 1 : 0;
            const float rounding = ImGui::GetStyle().FrameRounding;
            // It reaches under the rounded corners of the button it is a part of, which stands over the panel
            // in a child window of its own: so the square side shows no notch, hovered, pressed or lit, and
            // lit together the two read as one button
            ImVec2 groundMin = ImGui::GetItemRectMin();
            ImVec2 groundMax = ImGui::GetItemRectMax();
            if ( ( corners & ImDrawFlags_RoundCornersLeft ) == 0 )
                groundMin.x -= rounding;
            if ( ( corners & ImDrawFlags_RoundCornersRight ) == 0 )
                groundMax.x += rounding;
            drawList->ChannelsSetCurrent( 0 );
            drawList->AddRectFilled(
                groundMin, groundMax, ImGui::GetColorU32( groundColors[state] ), rounding, corners );
            drawList->ChannelsMerge();
            ImGui::PopStyleColor( 3 );
        }
        if ( !enabled )
            ImGui::EndDisabled();
    }
    ImGui::PopStyleColor( colorCount );
    return pressed && enabled;
}

void ribbonItemTooltip(
    const MR::MenuItemInfo& info, const std::string& description, const std::string& disableReason /*= {}*/ )
{
    const auto caption = MR::Locale::translate( info.getCaption().c_str(), info.localeDomainId );

    MR::RibbonFontHolder smallFont( MR::RibbonFontManager::FontType::Small );

    // Measured before the window opens: left to itself the tooltip takes the width of the caption
    // alone, and the description below is then wrapped one word per line.
    std::string fullText = caption;
    for ( const auto* line : { &description, &disableReason } )
        if ( !line->empty() )
            fullText += "\n" + *line;
    const auto textSize =
        ImGui::CalcTextSize( fullText.c_str(), nullptr, false, cRibbonItemTooltipMaxWidth * MR::UI::scale() );
    ImGui::SetNextWindowContentSize( textSize );

    ImGui::BeginTooltip();
    ImGui::TextUnformatted( caption.c_str() );
    if ( !description.empty() )
    {
        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        ImGui::TextWrapped( "%s", description.c_str() );
        ImGui::PopStyleColor();
    }
    // in red, as the ribbon writes why its own buttons cannot be pressed
    if ( !disableReason.empty() )
    {
        ImGui::PushStyleColor( ImGuiCol_Text, MR::Color::red().getUInt32() );
        ImGui::TextWrapped( "%s", disableReason.c_str() );
        ImGui::PopStyleColor();
    }
    ImGui::EndTooltip();
    smallFont.popFont();
}

bool beginTabBar( const char* strId, const ImGuiTabBarFlags flags /*= 0*/ )
{
    return beginTabBar( strId, {}, flags );
}

bool beginTabBar( const char* strId, const std::vector<std::string>& labels, const ImGuiTabBarFlags flags /*= 0*/ )
{
    HelpersUI::WithStyle tabsStyle( cDialogTabsStyle );
    // ImGui's own line runs wider than the bar, so it is turned off and endTabBar draws ours instead
    ImGui::PushStyleVar( ImGuiStyleVar_TabBarBorderSize, 0.f );
    // Worked out every frame: a move to another monitor changes the scale, and the captions that fitted
    // the padding of the design there may not fit it here
    const float framePaddingX = sDialogTabsFittingPaddingX( labels );
    // and the bar is measured here, not only in beginTabItem - this is what gives the bar its height
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { framePaddingX, sDialogTabsFramePaddingY() } );
    MR_FINALLY
    {
        ImGui::PopStyleVar( 2 );
    };

    const ImGuiID barId = ImGui::GetID( strId );
    const bool open = ImGui::BeginTabBar( strId, flags );
    if ( open )
    {
        auto& heights = sTabBarHeights[barId];
        // Forgotten when the window opens again: what its tabs held then says nothing about this case. Not on a frame
        // the bar was skipped - a bar inside a tab of another one is, all the while that other tab is shown, and
        // coming back to it must find the heights it left, or its tabs drop to their own and the dialog jumps. Such a
        // bar is not drawn the frame the window appears, so the opening is kept by the window and compared here. A
        // window may also open with no bar at all and show one later: a frame with none of its bars counts as a new
        // opening too, the outer bar being drawn on every frame the nested one is not
        const ImGuiWindow* root = ImGui::GetCurrentWindow()->RootWindow;
        const int frame = ImGui::GetFrameCount();
        auto& opening = sWindowOpenings[root->ID];
        if ( root->Appearing || opening.seenFrame < frame - 1 )
            opening.openedFrame = frame;
        opening.seenFrame = frame;
        if ( heights.openedFrame != opening.openedFrame )
        {
            heights = {};
            heights.openedFrame = opening.openedFrame;
        }
        heights.tabIndex = 0;
        sTabBarStack.push_back( { .id = barId, .framePaddingX = framePaddingX } );
    }
    return open;
}

void endTabBar()
{
    // The three values are read rather than pushed: nothing of ImGui draws these lines
    ImGuiHelpers::drawTabBarUnderline(
        styleColor( cDialogTabsStyle, "TabBarLineColor" ).getUInt32(),
        styleColor( cDialogTabsStyle, "TabAccentColor" ).getUInt32(),
        styleFloat( cDialogTabsStyle, "TabBarBorderSize" ) );

    ImGui::EndTabBar();
    if ( !sTabBarStack.empty() )
        sTabBarStack.pop_back();
}

bool beginTabItem( const char* label, bool* pOpen /*= nullptr*/, ImGuiTabItemFlags flags /*= 0*/ )
{
    // Not through MR::UI::beginTabItem: it adds 2 and 4 to the frame padding, and the padding of the
    // design is what makes a tab as wide as it is. Its two TestEngine lines are kept, so ui tests still see a tab
    HelpersUI::WithStyle tabsStyle( cDialogTabsStyle );

    // The same padding the bar was measured with, the one its captions fit; the style's own outside a bar of ours
    const float framePaddingX =
        sTabBarStack.empty() ? ImGui::GetStyle().FramePadding.x : sTabBarStack.back().framePaddingX;
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { framePaddingX, sDialogTabsFramePaddingY() } );
    MR_FINALLY
    {
        ImGui::PopStyleVar();
    };

    if ( auto opt = MR::UI::TestEngine::createValueTentative<bool>( label ); opt && *opt )
        flags |= ImGuiTabItemFlags_SetSelected;

    // Counted whether the tab is the one shown or not: the order of the bar is what tells them apart
    const int tabIndex = sTabBarStack.empty() ? -1 : sTabBarHeights[sTabBarStack.back().id].tabIndex++;
    const bool result = ImGui::BeginTabItem( label, pOpen, flags );
    if ( result )
    {
        // Content stands off bar by window padding on top of row spacing: with spacing alone it touched tabs
        if ( const float extra = ImGui::GetStyle().WindowPadding.y; extra > 0.f )
            ImGui::GetCurrentWindow()->DC.CursorPos.y += extra;
    }
    if ( result && !sTabBarStack.empty() )
    {
        auto& bar = sTabBarStack.back();
        bar.openTabIndex = tabIndex;
        bar.openTabTop = ImGui::GetCursorPosY();
    }

    (void)MR::UI::TestEngine::createValue( label, result, false, true );
    return result;
}

void endTabItem()
{
    if ( !sTabBarStack.empty() )
    {
        auto& bar = sTabBarStack.back();
        if ( bar.openTabIndex >= 0 )
        {
            auto& heights = sTabBarHeights[bar.id];
            const float height = ImGui::GetCursorPosY() - bar.openTabTop;
            if ( bar.openTabIndex == 0 )
            {
                heights.baseHeight = height;
            }
            else
            {
                heights.otherTabsHeight = std::max( { heights.otherTabsHeight, heights.baseHeight, height } );
                // The gap, however small, moved over exactly: a Dummy brings a row's spacing with it, so one of less
                // than that spacing could not be given and the window moved by it at every switch. The bottom is where
                // the tallest tab leaves it - its last item ends a spacing above the cursor
                if ( const float gap = heights.otherTabsHeight - height; gap > 0.f )
                {
                    ImGuiWindow* window = ImGui::GetCurrentWindow();
                    window->DC.CursorPos.y += gap;
                    window->DC.CursorMaxPos.y =
                        std::max( window->DC.CursorMaxPos.y, window->DC.CursorPos.y - ImGui::GetStyle().ItemSpacing.y );
                }
            }
        }
        bar.openTabIndex = -1;
    }
    ImGui::EndTabItem();
}

bool collapsingHeader( const char* label, const ImGuiTreeNodeFlags flags /*= ImGuiTreeNodeFlags_None*/ )
{
    PLUGIN_DIALOG_INNER_COLLAPSING_HEADER_STYLE_GUARD;
    return MR::RibbonButtonDrawer::CustomCollapsingHeader( label, flags );
}

CollapsingBlock::CollapsingBlock( const char* label, ImGuiTreeNodeFlags flags )
{
    open_ = collapsingHeader( label, flags );
    if ( !open_ )
        return;

    indentPx_ = sCollapsingBlockIndent();

    // Remember the bar's screen X and body-start Y just before we indent and draw the body.
    const ImVec2 screen = ImGui::GetCursorScreenPos();
    barScreenX_ = screen.x + indentPx_ * 0.5f;
    barStartScreenY_ = screen.y;

    ImGui::Indent( indentPx_ );
}

CollapsingBlock::~CollapsingBlock()
{
    if ( !open_ )
        return;

    const float barEndScreenY = ImGui::GetCursorScreenPos().y;
    ImGui::Unindent( indentPx_ );

    sDrawCollapsingBlockBar( barScreenX_, barStartScreenY_, barEndScreenY );
    ImGui::Dummy( { 0.f, sCollapsingBlockBottomPadding() } );
}

float comboExtraWidth()
{
    // MR::UI::combo pushes a padding of its own and cuts the text it writes at an arrow as wide as the
    // combo is tall, so neither number comes from the style around it
    const float scale = MR::UI::scale();
    const float arrow = 2.f * MR::StyleConsts::CustomCombo::framePadding.y * scale + ImGui::GetTextLineHeight();
    return MR::StyleConsts::CustomCombo::framePadding.x * scale + arrow;
}

bool combo(
    const char* label, int* value, const std::vector<std::string>& options, bool showPreview /*= true*/,
    const std::vector<std::string>& tooltips /*= {}*/, const std::string& defaultText /*= "Not selected" */ )
{
    COMBOBOX_STYLE_GUARD;
    const float padY = std::max( 0.f, ( scaleScreenPoint( cComboHeight ) - ImGui::GetFontSize() ) * 0.5f );
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { ImGui::GetStyle().FramePadding.x, padY } );
    MR_FINALLY
    {
        ImGui::PopStyleVar();
    };

    // combo and caption as one item, so a tooltip of the caller answers to either of them
    ImGui::BeginGroup();
    // ImGui draws the caption in the colour of the value; the design has it quieter, so we draw it
    const std::string labelStr = label;
    const auto caption = labelStr.substr( 0, labelStr.find( "##" ) );
    const std::string id = caption.empty() ? labelStr : "##" + labelStr;

    // The caption is hidden from MR::UI::combo along with the name a scenario addresses, so the name is
    // registered here; where nothing is hidden MR::UI::combo registers it itself
    bool changed = id != labelStr && sChoiceOverriddenByTest( labelStr, value, options, defaultText );

    // MR::UI::combo takes the width raw instead of through CalcItemWidth, so a negative one - the usual
    // "all that is left of the line" - collapses its box: the preview goes unwritten and the arrow is
    // drawn over the item before it. Resolved here, where every caller of ours passes through
    ImGui::SetNextItemWidth( ImGui::CalcItemWidth() );
    changed |= MR::UI::combo( id.c_str(), value, options, showPreview, tooltips, defaultText );

    if ( !caption.empty() )
    {
        ImGui::SameLine( 0.f, ImGui::GetStyle().ItemInnerSpacing.x );
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor( ImGuiCol_Text, SI::UI::styleColor( cComboBoxStyle, "LabelColor" ) );
        ImGui::TextUnformatted( caption.c_str() );
        ImGui::PopStyleColor();
    }
    ImGui::EndGroup();

    if ( !changed )
        return false;
    if ( value && *value >= 0 && *value < (int)options.size() )
        Logs::info( "Combo `{}` selected option `{}`", label, options[*value] );
    else
        Logs::info( "Combo `{}` selected index {}", label, *value );
    return true;
}

bool comboCheckboxes(
    const char* label, const std::vector<std::string>& options, std::vector<bool>& checked, const std::string& noneText,
    bool* listOpen /*= nullptr*/ )
{
    checked.resize( options.size(), false );

    // the look and the caption of combo above: the same box, only the list holds checkboxes
    COMBOBOX_STYLE_GUARD;
    const float padY = std::max( 0.f, ( scaleScreenPoint( cComboHeight ) - ImGui::GetFontSize() ) * 0.5f );
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { ImGui::GetStyle().FramePadding.x, padY } );
    MR_FINALLY
    {
        ImGui::PopStyleVar();
    };

    ImGui::BeginGroup();
    const std::string labelStr = label;
    const auto caption = labelStr.substr( 0, labelStr.find( "##" ) );
    const std::string id = caption.empty() ? labelStr : "##" + labelStr;

    std::string preview;
    for ( size_t i = 0; i < options.size(); ++i )
        if ( checked[i] )
            preview += ( preview.empty() ? "" : ", " ) + options[i];
    if ( preview.empty() )
        preview = noneText;

    bool changed = false;
    ImGui::SetNextItemWidth( ImGui::CalcItemWidth() );
    // Without the test engine: for it beginCombo answers true even with the list closed, so that items drawn through
    // MR::UI::comboElem register themselves; checkboxes are no such items and would be drawn into the window
    const bool open = MR::UI::beginCombo( id.c_str(), preview, false );
    if ( listOpen )
        *listOpen = open;
    if ( open )
    {
        for ( size_t i = 0; i < options.size(); ++i )
        {
            bool value = checked[i];
            const std::string itemLabel = options[i] + "##" + std::to_string( i );
            if ( checkbox( itemLabel.c_str(), &value ) )
            {
                checked[i] = value;
                changed = true;
                Logs::info( "Combo `{}` option `{}` {}", label, options[i], value ? "checked" : "unchecked" );
            }
        }
        MR::UI::endCombo();
    }

    if ( !caption.empty() )
    {
        ImGui::SameLine( 0.f, ImGui::GetStyle().ItemInnerSpacing.x );
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor( ImGuiCol_Text, SI::UI::styleColor( cComboBoxStyle, "LabelColor" ) );
        ImGui::TextUnformatted( caption.c_str() );
        ImGui::PopStyleColor();
    }
    ImGui::EndGroup();
    return changed;
}

void drawAsyncLoad(
    AsyncLoad& load, const std::function<void()>& onTriggerLoad, const std::function<void()>& onDrawLoaded,
    const char* loadingText )
{
    if ( load.state == AsyncLoadState::NotLoaded && onTriggerLoad )
        onTriggerLoad();

    if ( load.state != AsyncLoadState::Loaded )
    {
        sPumpFrameIfLoading( load );
        ImGui::TextDisabled( "%s", loadingText ? loadingText : _tr( "Loading..." ) );
        return;
    }

    if ( onDrawLoaded )
        onDrawLoaded();
    if ( !load.error.empty() )
        ImGui::TextDisabled( "%s", load.error.c_str() );
}

void comboAsyncLoad(
    const char* label, const std::string& previewText, AsyncLoad& load, const std::function<void()>& onTriggerLoad,
    const std::function<void()>& onDrawOptions )
{
    // Same two-layer styling as the static combo() above (SI JSON theme + MR combo primitive)
    // so both variants stay visually identical.
    COMBOBOX_STYLE_GUARD;
    // Pump at the combo level too: the response callback still needs frames to land even if
    // the popup is closed mid-fetch.
    sPumpFrameIfLoading( load );
    // Disable test-engine integration: it would force beginCombo true and re-trigger the load every frame.
    if ( MR::UI::beginCombo( label, previewText, /*enableTestEngine=*/false ) )
    {
        drawAsyncLoad( load, onTriggerLoad, onDrawOptions );
        MR::UI::endCombo();
    }
}

float checkboxHeight()
{
    // the very measure the box is drawn by, taken under the same style
    HelpersUI::WithStyle styleGuard( cCheckboxStyle );
    return ImGui::GetFrameHeight();
}

bool checkbox( const char* label, bool* value, const std::string& overridingStyle )
{
    const bool ticked = value && *value;
    const ImVec2 boxPos = ImGui::GetCursorScreenPos(); // the item rect afterwards holds the caption too
    bool changed = false;
    {
        // ImGui's own box: MR::UI::checkbox empties the background of a ticked one and fills it with
        // the gradient texture of a button, which no style of ours can reach.
        HelpersUI::WithStyle styleGuard( sTickStyle( ticked ) );
        HelpersUI::WithStyle overriding( overridingStyle );

        // and ImGui's own tick is drawn in nothing, so that ours takes its place
        const ImU32 markColor = ImGui::GetColorU32( ImGuiCol_CheckMark );
        const float side = ImGui::GetFrameHeight();
        if ( ticked )
            ImGui::PushStyleColor( ImGuiCol_CheckMark, 0 );
        changed = ImGui::Checkbox( label, value );
        if ( ticked )
        {
            ImGui::PopStyleColor();
            sDrawCheckMark( boxPos, side, markColor );
        }
    }

    // and what MR::UI::checkbox does around it: a checkbox is clicked by name from an autotest
    if ( const auto fromTest = MR::UI::TestEngine::createValue( label, *value, false, true ) )
    {
        *value = *fromTest;
        changed = true;
        ImGui::MarkItemEdited( ImGui::GetID( label ) );
    }

    if ( changed )
        Logs::info( "Checkbox (checkbox) `{}` {}", label, *value ? "checked" : "unchecked" );
    return changed;
}

bool radioButton( const char* label, int* value, int valButton, const std::string& overridingStyle )
{
    // as MR::UI::radioButton does: an autotest picks one of the choices by its name
    bool changed = MR::UI::TestEngine::createButton( label );
    if ( changed && value )
        *value = valButton;

    HelpersUI::WithStyle styleGuard( sTickStyle( value && *value == valButton, /*round=*/true ) );
    HelpersUI::WithStyle overriding( overridingStyle );
    if ( ImGui::RadioButton( label, value, valButton ) )
        changed = true;

    if ( changed )
        Logs::info( "RadioButton `{}` chosen", label );
    return changed;
}

bool radioButton( const char* label, const bool selected )
{
    bool changed = MR::UI::TestEngine::createButton( label );

    HelpersUI::WithStyle styleGuard( sTickStyle( selected, /*round=*/true ) );
    if ( ImGui::RadioButton( label, selected ) )
        changed = true;

    if ( changed )
        Logs::info( "RadioButton `{}` chosen", label );
    return changed;
}

void separator( const bool compact /*= false*/, const std::optional<float> spacingAfter /*= {}*/ )
{
    // One style for every separator of ours, so that they look the same wherever they are drawn
    HelpersUI::WithStyle separatorStyle( cSeparatorStyle );
    ImGuiHelpers::separator( {}, compact, spacingAfter );
}

void hintText( const std::string& text )
{
    HelpersUI::WithStyle styleGuard( cHintTextStyle );
    ImGui::TextUnformatted( text.c_str() );
}

void sectionHeader( const std::string& title, const bool withDivider /*= true*/ )
{
    if ( withDivider )
    {
        HelpersUI::WithStyle separatorStyle( cSeparatorStyle );
        ImGui::Separator();
    }

    hintText( title );
}

void sectionHeaderInline( const std::string& title, const bool compact /*= false*/ )
{
    // One style for the line and for the title standing on it; spacing of the closing Dummy is taken
    // back by ImGuiHelpers::separator itself, for every caller alike
    HelpersUI::WithStyle separatorStyle( cSeparatorStyle );
    ImGuiHelpers::separator( title, compact );
}

void separatorIconic(
    const std::string text, const MR::Vector2f& iconSizeUnscaled, std::function<void()> drawIconCallback,
    bool textFirst /*= true*/, const bool compact /*= false*/ )
{
    // The same style as every other separator: the line and the text on it, icon or no icon
    HelpersUI::WithStyle separatorStyle( cSeparatorStyle );

    const float menuScaling = MR::UI::scale();

    // MeshLib tops a line up to the block spacing above as well as below, as ImGuiHelpers::separator says;
    // compact wants neither, nor the cells of the table to pad the row above and below the line
    const auto& style = ImGui::GetStyle();
    const float blockSpacing = MR::cSeparateBlocksSpacing * menuScaling;
    const bool addBlockSpacing = !compact && style.ItemSpacing.y < blockSpacing;
    if ( addBlockSpacing )
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + blockSpacing );
    if ( compact )
        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, { style.CellPadding.x, 0.f } );

    const float iconHeight = iconSizeUnscaled.y * menuScaling;
    const float shiftPosY = ( ImGui::GetTextLineHeight() - iconHeight ) / 2.f;
    const int elementsCount = 2 + ( text.empty() ? 0 : 1 );
    if ( ImGui::BeginTable(
             ( std::string( "SeparatorTable_" ) + text ).c_str(), elementsCount, ImGuiTableFlags_SizingFixedFit ) )
    {
        auto addIcon = [&]()
        {
            if ( drawIconCallback )
            {
                ImGui::TableNextColumn();
                ImGui::SetCursorPosY( ImGui::GetCursorPosY() + shiftPosY );
                drawIconCallback();
            }
        };

        auto addText = [text]()
        {
            if ( !text.empty() )
            {
                ImGui::TableNextColumn();
                ImGui::Text( "%s", text.c_str() );
            }
        };

        auto addSeparator = [&]()
        {
            ImGui::TableNextColumn();
            ImGui::SetCursorPosY( ImGui::GetCursorPosY() + std::round( ImGui::GetTextLineHeight() * 0.5f ) );
            ImGui::Separator();
        };

        if ( drawIconCallback )
            ImGui::TableSetupColumn( "##icon" );
        if ( !text.empty() )
            ImGui::TableSetupColumn( "##text" );
        ImGui::TableSetupColumn( "##separator", ImGuiTableColumnFlags_WidthStretch );

        if ( textFirst )
        {
            addText();
            addIcon();
        }
        else
        {
            addIcon();
            addText();
        }

        addSeparator();
        ImGui::EndTable();
    }

    if ( compact )
    {
        ImGui::PopStyleVar();
        // the table is spaced as an item of its own, the way the closing Dummy of ImGuiHelpers::separator is:
        // taken back the same way, so that what follows stands a window spacing under the line and no more
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y );
    }

    if ( shiftPosY < 0.f )
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + shiftPosY );

    if ( addBlockSpacing )
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + blockSpacing );
}

void separatorWithInfo( const char* infoTooltip, const char* text /*= ""*/, const bool compact /*= false*/ )
{
    auto drawInfoImageCallback = [infoTooltip]()
    {
        SI::UI::infoImageWithTooltip( infoTooltip );
    };

    separatorIconic( text, { cInfoImageSize, cInfoImageSize }, drawInfoImageCallback, true, compact );
}

void icon(
    const std::string& iconFile, const float heightUnscaled /*= cHintIconHeightUnscaled*/,
    const std::optional<MR::Color>& color /*= {}*/ )
{
    // The ink of the text around it unless the caller names another, so that a SameLine puts that text
    // beside an icon of the same colour
    const ImVec4& textColor = ImGui::GetStyleColorVec4( ImGuiCol_Text );
    ImGuiHelpers::icon(
        iconFile, heightUnscaled, color.value_or( MR::Color( textColor.x, textColor.y, textColor.z, textColor.w ) ) );
}

void hintKey( const std::string& text, const MR::Vector2f& sizeUnscaled /*= cHintKeySizeUnscaled*/ )
{
    const float scale = MR::UI::scale();
    HelpersUI::WithStyle keyStyle( cInfoFrameKeyStyle );
    // The outline is the one the panel draws with; the style says only how the corner is cut
    ImGuiHelpers::pseudoButton(
        text.c_str(), styleColor( cInfoFrameStyle, ImGuiCol_Border ).getUInt32(),
        { sizeUnscaled.x * scale, sizeUnscaled.y * scale } );
}

bool logoImage( const ImVec2& boxScaled )
{
    const auto native = sSvgNativeSize( cLogoIcon );
    if ( !native )
    {
        Logs::error( "The logo {} is not in the resources", cLogoIcon );
        return false;
    }

    // Whole pixels, and on the pixel grid: an svg is rasterized at the size asked for and uploaded with
    // a discrete filter, so a quad half a pixel off drops and doubles columns and the curve frays.
    const float fit = std::min( boxScaled.x / native->x, boxScaled.y / native->y );
    const ImVec2 size{ std::round( native->x * fit ), std::round( native->y * fit ) };

    const ImVec2 corner = ImGui::GetCursorPos();
    const ImVec2 screen = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(
        { std::round( screen.x + ( boxScaled.x - size.x ) * 0.5f ),
          std::round( screen.y + ( boxScaled.y - size.y ) * 0.5f ) } );
    if ( const auto image = ImGuiHelpers::loadIconSVG( cLogoIcon, size ) )
        ImGui::Image( *image, size );

    // the box is what is laid out, not the mark, so that a taller or shorter one moves nothing around it
    ImGui::SetCursorPos( corner );
    ImGui::Dummy( boxScaled );
    return true;
}

bool hasLogo()
{
    return sSvgNativeSize( cLogoIcon ).has_value();
}

bool wideLogoImage( const float heightScaled )
{
    const auto native = sSvgNativeSize( cWideLogoIcon );
    if ( !native )
    {
        // the mark alone then, in a box of its own proportions at the height asked for
        return logoImage( { heightScaled * cMarkInWideLogoRatio, heightScaled } );
    }

    // Whole pixels, and on the pixel grid, for the reason logoImage gives
    const ImVec2 size{ std::round( native->x * heightScaled / native->y ), std::round( heightScaled ) };
    const ImVec2 screen = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos( { std::round( screen.x ), std::round( screen.y ) } );
    if ( const auto image = ImGuiHelpers::loadIconSVG( cWideLogoIcon, size ) )
        ImGui::Image( *image, size );
    else
        ImGui::Dummy( size );
    return true;
}

bool hasWideLogo()
{
    return sSvgNativeSize( cWideLogoIcon ).has_value();
}

void infoImage()
{
    const float sizeScaled = cInfoImageSize * MR::UI::scale(); // squared by design

    // grey beside the name of a dialog and dark once the cursor is on it. Asked of the mouse rather than
    // of the item, since an image is no item: it is never hovered as far as ImGui is concerned.
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const bool hovered = ImGui::IsMouseHoveringRect( corner, { corner.x + sizeScaled, corner.y + sizeScaled } );
    const MR::Color tint = styleColor( cDialogInfoIconStyle, hovered ? "HoveredIconColor" : "IconColor" );

    // Box is laid out either way, so missing file leaves gap instead of shifting its neighbour
    if ( const auto image = ImGuiHelpers::loadIconSVG( cHelpIcon, { sizeScaled, sizeScaled }, tint ) )
        ImGui::Image( *image, { sizeScaled, sizeScaled } );
    else
        ImGui::Dummy( { sizeScaled, sizeScaled } );
}

void infoImageWithTooltip( const char* infoTooltip )
{
    infoImage();
    setInfoTooltipIfHovered( infoTooltip );
}

float infoImageSize()
{
    return cInfoImageSize;
}

void setInfoTooltipIfHovered( const char* infoTooltip )
{
    INFO_TOOLTIP_STYLE_GUARD;
    ImGuiHelpers::setTooltipIfHovered( infoTooltip );
}

void infoFrameTooltipIfHovered( const std::function<void()>& drawContent )
{
    HelpersUI::WithStyle tooltipStyle( cInfoFrameTooltipStyle );
    ImGuiHelpers::tooltipIfHovered( drawContent );
}

void infoFrame( const std::function<void()>& drawContent )
{
    auto drawlist = ImGui::GetCurrentWindow()->DrawList;
    auto rectTopLeft = ImGui::GetCursorPos() + ImGui::GetWindowPos();
    auto topLeft = ImGui::GetCursorScreenPos();
    const float rectWidth = ImGui::GetContentRegionAvail().x;

    const MR::Color regionColor = styleColor( cInfoFrameStyle, ImGuiCol_FrameBg );
    // The corner of the plate and the room its content keeps from the edge are one number of the design,
    // already scaled by the style
    const float effectiveRounding = styleFloat( cInfoFrameStyle, "FrameRounding" );

    // Background FillRect is to be drawn before content.
    // But we do not know required size of rect until content is precessed.
    // This will do the trick of correct render order.
    ImDrawListSplitter splitter;
    splitter.Split( drawlist, 2 );
    splitter.SetCurrentChannel( drawlist, 1 );
    ImGui::SetCursorPos( ImGui::GetCursorPos() + ImVec2( 0, effectiveRounding ) );

    ImGui::Indent( effectiveRounding );

    // Group with the same indentation and width
    ImGui::SetNextItemWidth( rectWidth - rectTopLeft.x - 2 * effectiveRounding );
    ImGui::BeginGroup();

    {
        // The hints are written in the font of the panel, which the style names along with its ground
        HelpersUI::WithStyle infoStyle( cInfoFrameStyle );
        drawContent();
    }

    ImGui::EndGroup();

    auto bottomLeft = ImGui::GetCursorScreenPos();
    const ImGuiStyle& style = ImGui::GetStyle();
    // do not include last added auto spacing into rect height
    const float lineSpacing = style.ItemSpacing.y;
    float rectHeight = bottomLeft.y - topLeft.y + effectiveRounding - lineSpacing;

    ImGui::Unindent( effectiveRounding );

    splitter.SetCurrentChannel( drawlist, 0 );
    drawlist->AddRectFilled(
        topLeft, topLeft + ImVec2{ rectWidth, rectHeight }, regionColor.getUInt32(), effectiveRounding );

    splitter.Merge( drawlist );

    ImGui::SetCursorPos( ImGui::GetCursorPos() + ImVec2( 0, effectiveRounding - 2 * lineSpacing ) );
    ImGui::Dummy( { 0.f, 0.f } );
    ImGui::Spacing();
}

MR::Color styleColor( const std::string& styleName, const ImGuiCol_ key )
{
    if ( const auto style = HelpersUI::StyleManager::instance().getStyle( styleName ) )
    {
        if ( const auto color = style->tryGetImGuiColor( key ) )
            return *color;
    }
    Logs::error( "Style: {} says nothing about the colour {}", styleName, int( key ) );
    return MR::Color( 255, 0, 255 );
}

MR::Color styleColor( const std::string& styleName, const std::string& key )
{
    if ( const auto style = HelpersUI::StyleManager::instance().getStyle( styleName ) )
    {
        if ( const auto color = style->tryGetOurColor( key ) )
            return *color;
    }
    Logs::error( "Style: {} says nothing about the colour {}", styleName, key );
    return MR::Color( 255, 0, 255 );
}

float styleFloat( const std::string& styleName, const std::string& parameter )
{
    if ( const auto style = HelpersUI::StyleManager::instance().getStyle( styleName ) )
    {
        if ( const auto value = style->tryGetStyleParamScaled( parameter ) )
            return *value;
    }
    Logs::error( "Style: {} says nothing about {}", styleName, parameter );
    return 0.f;
}

float styleFloatUnscaled( const std::string& styleName, const std::string& parameter )
{
    if ( const auto style = HelpersUI::StyleManager::instance().getStyle( styleName ) )
    {
        if ( const auto value = style->tryGetStyleParam( parameter ) )
            return *value;
    }
    Logs::error( "Style: {} says nothing about {}", styleName, parameter );
    return 0.f;
}

std::optional<float> styleFontSize( const std::string& styleName )
{
    const auto style = HelpersUI::StyleManager::instance().getStyle( styleName );
    const auto size = style ? style->tryGetFontSize() : std::nullopt;
    if ( !size )
        return std::nullopt;
    return *size * MR::UI::scale();
}

MR::Color dialogHeaderColor()
{
    return styleColor( cDialogHeaderStyle, ImGuiCol_TitleBg );
}

void drawDashedRoundedRect(
    ImDrawList* drawList, const ImVec2& min, const ImVec2& max, unsigned int color, float rounding, float thickness,
    float dashLen, float gapLen )
{
    const float r = rounding;
    drawList->PathArcTo( { min.x + r, min.y + r }, r, IM_PI, 1.5f * IM_PI );
    drawList->PathStroke( color, 0, thickness );
    drawList->PathArcTo( { max.x - r, min.y + r }, r, 1.5f * IM_PI, 2.f * IM_PI );
    drawList->PathStroke( color, 0, thickness );
    drawList->PathArcTo( { max.x - r, max.y - r }, r, 0.f, 0.5f * IM_PI );
    drawList->PathStroke( color, 0, thickness );
    drawList->PathArcTo( { min.x + r, max.y - r }, r, 0.5f * IM_PI, IM_PI );
    drawList->PathStroke( color, 0, thickness );

    const auto dashedLine = [&]( const ImVec2& a, const ImVec2& b )
    {
        sDashedLine( drawList, a, b, color, thickness, dashLen, gapLen );
    };
    dashedLine( { min.x + r, min.y }, { max.x - r, min.y } );
    dashedLine( { max.x, min.y + r }, { max.x, max.y - r } );
    dashedLine( { min.x + r, max.y }, { max.x - r, max.y } );
    dashedLine( { min.x, min.y + r }, { min.x, max.y - r } );
}

bool beginDialogTable(
    const char* id, const int columnsCount, const ImGuiTableFlags flags, const ImVec2& size, const float headerHeight )
{
    const float rounding = styleFloat( cDialogTableStyle, "FrameRounding" );
    const ImVec2 topLeft = ImGui::GetCursorScreenPos();
    const ImVec2 bottomRight{
        topLeft.x + ( size.x > 0.f ? size.x : ImGui::GetContentRegionAvail().x ), topLeft.y + size.y };

    // Ground of its own: none. A table of the design stands on the dialog, and only its header is
    // filled - a plate under the rows would be a grey box where the design has nothing
    auto* drawList = ImGui::GetWindowDrawList();
    if ( headerHeight > 0.f )
        drawList->AddRectFilled(
            topLeft, { bottomRight.x, topLeft.y + headerHeight },
            styleColor( cDialogTableStyle, ImGuiCol_TableHeaderBg ).getUInt32(), rounding,
            ImDrawFlags_RoundCornersTop );

    // ImGui would square what the plate has rounded, so its own header ground and outer frame step aside
    ImGui::PushStyleColor( ImGuiCol_TableHeaderBg, ImVec4( 0.f, 0.f, 0.f, 0.f ) );
    // the scrollbar belongs to the table and is drawn while it closes, so the style is pushed before it opens
    sDialogTablePlates.emplace_back().rect = { topLeft.x, topLeft.y, bottomRight.x, bottomRight.y };

    // PadOuterX because the outer borders are gone: without them ImGui drops the padding of the first
    // and the last column, and what they write stands against the frame
    const ImGuiTableFlags plateFlags =
        ( flags & ~ImGuiTableFlags_BordersOuter ) | ImGuiTableFlags_BordersInner | ImGuiTableFlags_PadOuterX;
    if ( !ImGui::BeginTable( id, columnsCount, plateFlags, size ) )
    {
        sDialogTablePlates.pop_back();
        ImGui::PopStyleColor();
        return false;
    }

    return true;
}

void endDialogTable()
{
    ImGui::EndTable();
    ImGui::PopStyleColor();

    const ImVec4 plate = sDialogTablePlates.back().rect;
    sDialogTablePlates.pop_back();
    // the frame goes over the table: a rule of ImGui reaching the edge ends under it rather than beside it
    ImGui::GetWindowDrawList()->AddRect(
        { plate.x, plate.y }, { plate.z, plate.w },
        styleColor( cDialogTableStyle, ImGuiCol_TableBorderStrong ).getUInt32(),
        styleFloat( cDialogTableStyle, "FrameRounding" ), 0, MR::UI::scale() );
}

bool dialogTableRowSelectable( const char* label, const bool selected )
{
    HelpersUI::WithStyle styleGuard( cDialogTableRowStyle );
    return ImGuiHelpers::tableRowSelectable( label, selected );
}

void note( const std::string& text )
{
    HelpersUI::WithStyle styleGuard( cDialogNoteStyle );

    // Taken back off ImGui rather than out of the style: the style has applied them already, and the
    // padding of a plate is a pair, which the style reads as a number of its own only for the scalars
    const float scale = MR::UI::scale();
    const ImGuiStyle& style = ImGui::GetStyle();

    // textOnBackground draws the padding of the plate outside the item it reserves, so the plate leans
    // on whatever stands above and below it. Room for it is kept here, where the padding is known
    ImGui::SetCursorPosY( ImGui::GetCursorPosY() + style.FramePadding.y );
    textOnBackground(
        text.c_str(), styleColor( cDialogNoteStyle, ImGuiCol_FrameBg ),
        { style.FramePadding.x / scale, style.FramePadding.y / scale }, style.FrameRounding / scale );
    ImGui::SetCursorPosY( ImGui::GetCursorPosY() + style.FramePadding.y );
}

MR::Vector2f notePlateSize(
    const std::string& iconFile, const std::string& prefix, const std::string& count, const std::string& text )
{
    HelpersUI::WithStyle styleGuard( cPanelNoteStyle );
    const auto parts = sNotePlateParts( iconFile, prefix, count, text );
    const ImGuiStyle& style = ImGui::GetStyle();
    return { parts.width + 2.f * style.FramePadding.x, parts.height + 2.f * style.FramePadding.y };
}

void notePlate(
    const std::string& iconFile, const std::string& prefix, const std::string& count, const std::string& text,
    const std::optional<MR::Color>& iconColor /*= {}*/ )
{
    HelpersUI::WithStyle styleGuard( cPanelNoteStyle );
    const auto parts = sNotePlateParts( iconFile, prefix, count, text );
    const ImGuiStyle& style = ImGui::GetStyle();

    const ImVec2 start = ImGui::GetCursorScreenPos();
    const ImVec2 end{
        start.x + parts.width + 2.f * style.FramePadding.x, start.y + parts.height + 2.f * style.FramePadding.y };
    ImGui::GetWindowDrawList()->AddRectFilled(
        start, end, ImGui::GetColorU32( ImVec4( styleColor( cPanelNoteStyle, ImGuiCol_FrameBg ) ) ),
        style.FrameRounding );

    // The pieces are written onto the draw list rather than laid out: a text item takes the baseline of
    // the line it is put on, which an icon beside it has already moved, and the shifts add up until the
    // last piece stands below the plate
    const float contentTop = start.y + style.FramePadding.y;
    float left = start.x + style.FramePadding.x;

    // Without a colour the mark keeps the one of its file: the orange of a warning says what it is by
    // itself, and a style colour would paint over it
    ImGui::SetCursorScreenPos( { left, contentTop + 0.5f * ( parts.height - parts.iconHeight ) } );
    ImGuiHelpers::icon( iconFile, cNotePlateIconHeightUnscaled, iconColor );
    left += parts.iconWidth + style.ItemInnerSpacing.x;

    auto* drawList = ImGui::GetWindowDrawList();
    const auto piece = [&]( const std::string& written )
    {
        if ( written.empty() )
            return;
        const ImVec2 size = ImGui::CalcTextSize( written.c_str() );
        drawList->AddText(
            ImGui::GetFont(), ImGui::GetFontSize(), { left, contentTop + 0.5f * ( parts.height - size.y ) },
            ImGui::GetColorU32( ImGuiCol_Text ), written.c_str() );
        left += size.x + style.ItemInnerSpacing.x;
    };

    piece( prefix );
    {
        // The count is the one part the design writes in bold
        HelpersUI::WithStyle countStyle( cPanelNoteAccentStyle );
        piece( count );
    }
    piece( text );

    // The plate is one item of the layout, whatever stands inside it
    ImGui::SetCursorScreenPos( start );
    ImGui::Dummy( { end.x - start.x, end.y - start.y } );
}

void textOnBackground(
    const char* text, const MR::Color& backgroundColor, const MR::Vector2f& paddingUnscaled, float roundingUnscaled )
{
    const float menuScaling = MR::UI::scale();
    const ImVec2 padding{ paddingUnscaled.x * menuScaling, paddingUnscaled.y * menuScaling };
    const float rounding = roundingUnscaled * menuScaling;

    const ImVec2 textSize = ImGui::CalcTextSize( text );
    const ImVec2 cursorWindow = ImGui::GetCursorPos();
    const ImVec2 cursorScreen = ImGui::GetCursorScreenPos();

    // Pill rect — extends `padding` above/below the text bbox and to the left/right.
    const ImVec2 pillMin{ cursorScreen.x, cursorScreen.y - padding.y };
    const ImVec2 pillMax{ cursorScreen.x + textSize.x + 2.f * padding.x, cursorScreen.y + textSize.y + padding.y };
    ImGui::GetWindowDrawList()->AddRectFilled(
        pillMin, pillMax, ImGui::GetColorU32( ImVec4( backgroundColor ) ), rounding );

    // Render text shifted right by padding.x so it sits inside the pill.
    ImGui::SetCursorPos( { cursorWindow.x + padding.x, cursorWindow.y } );
    ImGui::TextUnformatted( text );

    // Reserve the trailing pill padding so a subsequent SameLine measures its
    // spacing from the pill's right edge rather than from the inner text bbox.
    ImGui::SameLine( 0.f, padding.x );
    ImGui::Dummy( { 0.f, 0.f } );
}

} // namespace SI::UI
