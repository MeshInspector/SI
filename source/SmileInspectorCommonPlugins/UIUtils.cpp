#include "UIUtils.h"

#include "SmileInspectorPluginsUtils.h"
#include "UIStyleGuards.h"

#include "DataModelUtils/PermissionsUtils.h"

#include "DataModel/RoundingPrecision.h"

#include "Utils/StringUtils.h"

#include "MRViewer/ImGuiMenu.h"
#include "MRViewer/MRColorTheme.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRUITestEngine.h"

#ifdef __EMSCRIPTEN__
#include "UIStyleManager.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewerInstance.h"

#include <emscripten.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <unordered_map>
#endif

namespace
{

constexpr char PERMISSION_PREFIX[] = "[permission_";
constexpr int PERMISSION_PREFIX_SIZE = sizeof( PERMISSION_PREFIX ) - 1;

// The test engine marks a widget under BeginDisabled itself, yet hands back a press of it all the same
bool sRegisterTestEngineButton( const char* name, const bool disabledByFlags = false )
{
    const bool disabled = disabledByFlags || ( ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled );
    const bool simulatedClick =
        MR::UI::TestEngine::createButton( name, { .disabledReason = disabledByFlags ? "disabled" : "" } );
    return simulatedClick && !disabled;
}

bool doUnderlineFirstLetter( const char* label, const ImGuiKey key )
{
    if ( key == ImGuiKey_None )
        return false;
    if ( label == nullptr || label[0] == '\0' )
        return false;

    const char* keyName = ImGui::GetKeyName( key );
    if ( keyName && keyName[0] != '\0' && keyName[1] == '\0' )
    {
        unsigned char keyChar = static_cast<unsigned char>( keyName[0] );
        unsigned char labelFirst = static_cast<unsigned char>( label[0] );
        if ( std::tolower( keyChar ) == std::tolower( labelFirst ) )
            return true;
    }
    return false;
}

// if true, cannot be clicked
bool isButtonDisabled( const char* disableReason )
{
    return ( disableReason && *disableReason != '\0' );
}

bool buttonWorked( const bool buttonDisabled, const bool buttonClicked, const bool keyPressed )
{
    if ( buttonDisabled )
        return false;
    return buttonClicked || keyPressed;
}

bool isKeyPressed( const ImGuiKey key, const bool considerPressedKey )
{
    return considerPressedKey && ( key != ImGuiKey_None ) && MR::UI::checkKey( key );
}

// if the given button size is invalid,
// calculates the actual size according to its icon size and its label length (before ##)
MR::Vector2f getUpdatedButtonSize(
    const MR::Vector2f& initButtonSize, const char* buttonLabel,
    const std::optional<MR::Vector2f>& iconSize = std::nullopt )
{
    if ( !buttonLabel || *buttonLabel == '\0' )
        return initButtonSize;

    // find end of visible label (first "##" or end of string)
    const char* buttonLabelEnd = std::strstr( buttonLabel, "##" );
    if ( !buttonLabelEnd )
        buttonLabelEnd = buttonLabel + std::strlen( buttonLabel );

    constexpr float cAutoSizeThreshold = 0.f;

    float buttonWidth = initButtonSize.x;
    float buttonHeight = initButtonSize.y;
    if ( buttonWidth > cAutoSizeThreshold && buttonHeight > cAutoSizeThreshold )
        return initButtonSize;

    const auto& style = ImGui::GetStyle();
    const ImVec2 textSize = ImGui::CalcTextSize( buttonLabel, buttonLabelEnd );

    if ( buttonWidth <= cAutoSizeThreshold )
    {
        const float textWidth = textSize.x;
        const float iconWidth = iconSize ? iconSize->x : 0.f;
        const float extraWidth = iconSize ? style.ItemInnerSpacing.x : 0.f;
        buttonWidth = textWidth + extraWidth + iconWidth + 2.f * style.FramePadding.x;
    }

    if ( buttonHeight <= cAutoSizeThreshold )
    {
        const float textHeight = textSize.y;
        const float iconHeight = iconSize ? iconSize->y : 0.f;
        buttonHeight = std::max( textHeight, iconHeight ) + 2.f * style.FramePadding.y;
    }

    return { buttonWidth, buttonHeight };
}

const char* getDisableReasonWithPermission( const char* label, const char* disableReason )
{
    if ( !ImGuiHelpers::checkPermission( label ) )
        return NO_PERMISSION;
    return disableReason;
}

// The plate itself, wherever ImGui puts a tooltip - at the cursor - in @p viewportId
void sTooltipPlate(
    const char* tooltip, const char* disableReason, const std::string& windowStyle, const float maxWidthUnscaled,
    const ImGuiID viewportId )
{
    const bool hasTooltip = tooltip && *tooltip != '\0';
    const bool hasReason = disableReason && *disableReason != '\0';
    HelpersUI::WithStyle tooltipStyle( windowStyle );

    const ImGuiStyle& style = ImGui::GetStyle();
    const float maxWidthScaled = maxWidthUnscaled * MR::UI::scale();
    const float wrapWidth = maxWidthScaled - 2.0f * ( style.WindowPadding.x + style.WindowBorderSize );

    ImGui::SetNextWindowViewport( viewportId );
    ImGui::SetNextWindowSizeConstraints( { 0, 0 }, { maxWidthScaled, FLT_MAX } );
    ImGui::BeginTooltip();
    // We handle wrapping manually, do not use PushTextWrapPos here
    if ( hasTooltip )
        ImGuiHelpers::drawPseudoHTMLText( tooltip, wrapWidth );
    if ( hasReason )
    {
        // Only the text colour comes from the disabled style, the window keeps the one above.
        HelpersUI::WithStyle reasonStyle( "DisabledTooltip" );
        ImGuiHelpers::drawPseudoHTMLText( disableReason, wrapWidth );
    }
    ImGui::EndTooltip();
}

void sDrawTooltipPlate(
    const char* tooltip, const char* disableReason, const std::string& windowStyle, const float maxWidthUnscaled )
{
    const bool hasTooltip = tooltip && *tooltip != '\0';
    const bool hasReason = disableReason && *disableReason != '\0';
    if ( !hasTooltip && !hasReason )
        return;

    if ( !ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) || ImGui::IsItemActive() )
        return;

    // The viewport of the window the item belongs to, not the main one: a plugin dragged out of the
    // main window lives in a platform window of its own, and its tooltips have to live there too.
    sTooltipPlate( tooltip, disableReason, windowStyle, maxWidthUnscaled, ImGui::GetWindowViewport()->ID );
}

// The eye of a password field names what a click does, not what the state is: the eye over a hidden
// word shows it, the crossed one over a shown word hides it. The grey of the file takes the colour given
constexpr char cShowIcon[] = "eye_show.svg";
constexpr char cHideIcon[] = "eye_hide.svg";
constexpr float cEyeHeight = 20.0f; // unscaled, as the design draws it inside a field

void sEye( const ImVec2& center, const MR::Color& color, const bool shown )
{
    const float size = cEyeHeight * MR::UI::scale();
    ImGui::SetCursorScreenPos( { std::round( center.x - size * 0.5f ), std::round( center.y - size * 0.5f ) } );
    if ( const auto image = ImGuiHelpers::loadIconSVG( shown ? cHideIcon : cShowIcon, { size, size }, color ) )
        ImGui::Image( *image, { size, size } );
}

} // namespace

namespace ImGuiHelpers
{

std::string getLabelWithRemovedPermissionPart( const char* label )
{
    std::string winNameView = label;
    if ( auto pos = winNameView.find( PERMISSION_PREFIX, 0 ); pos != std::string_view::npos )
        return winNameView.substr( 0, pos );
    return winNameView;
}

template <typename... Args>
void LogUserAction( fmt::format_string<Args...> fmt, Args&&... args )
{
    Logs::info( fmt, std::forward<Args>( args )... );
}

bool button(
    const char* buttonLabel, const MR::Vector2f& buttonSize, const char* tooltip /*= nullptr*/,
    const char* disableReasonText /*= nullptr*/, const ImGuiKey key /*= ImGuiKey_None*/,
    const bool considerPressedKey /*= false*/, const bool defaultBtnParams /*= false*/ )
{
    const char* disableReason = getDisableReasonWithPermission( buttonLabel, disableReasonText );
    const bool disabled = isButtonDisabled( disableReason );
    if ( disabled )
        ImGui::BeginDisabled();

    MR::UI::ButtonCustomizationParams params;
    if ( !defaultBtnParams )
    {
        params.forceImGuiBackground = true;
        params.forceImguiTextColor = true;
    }
    params.underlineFirstLetter = doUnderlineFirstLetter( buttonLabel, key );
    params.enabled = !disabled;

    const std::string actualButtonLabel = getLabelWithRemovedPermissionPart( buttonLabel );
    const MR::Vector2f actualButtonSize = getUpdatedButtonSize( buttonSize, actualButtonLabel.c_str() );

    // A caption too wide goes onto more lines, as buttonIconicSvg breaks one, whatever the height of the button: the
    // lines stand over its middle, each centred on its own
    const std::vector<std::string> captionLines = buttonCaptionLines( actualButtonLabel, actualButtonSize.x );
    const float lineHeight = ImGui::GetTextLineHeight();
    const bool wrapped = captionLines.size() > 1;

    bool buttonClicked = false;
    if ( !wrapped )
    {
        buttonClicked = MR::UI::buttonEx( actualButtonLabel.c_str(), actualButtonSize, params );
    }
    else
    {
        // The colour the button would write its caption in: the ribbon's for a button of MeshLib's look, else the
        // style's. GetColorU32 and not the style colour: only the former takes the alpha BeginDisabled lowered.
        // Taken before the button, whose own caption is made invisible below
        const ImU32 textColor = params.forceImguiTextColor
            ? ImGui::GetColorU32( ImGuiCol_Text )
            : MR::ColorTheme::getRibbonColor( MR::ColorTheme::RibbonColorsType::GradBtnText ).getUInt32();

        // The button keeps its label and so its id: the look of its state is worked out by that id from outside
        // (SI::UI::button), and a press stays the same item when the width crosses the wrap. Only the caption it
        // would draw on one line is hidden, through the colour of the style, the lines are drawn over it
        params.underlineFirstLetter = false; // drawn below with the first line
        params.forceImguiTextColor = true;
        ImGui::PushStyleColor( ImGuiCol_Text, MR::Color::transparent().getUInt32() );
        ImGui::PushStyleColor( ImGuiCol_TextDisabled, MR::Color::transparent().getUInt32() );
        buttonClicked = MR::UI::buttonEx( actualButtonLabel.c_str(), actualButtonSize, params );
        ImGui::PopStyleColor( 2 );

        const ImRect rect( ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );
        const float top = rect.GetCenter().y - lineHeight * float( captionLines.size() ) * 0.5f;
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        for ( size_t i = 0; i < captionLines.size(); ++i )
        {
            const auto& line = captionLines[i];
            const ImVec2 linePos(
                rect.GetCenter().x - ImGui::CalcTextSize( line.c_str() ).x * 0.5f, top + lineHeight * float( i ) );
            drawList->AddText( linePos, textColor, line.c_str() );
            if ( i == 0 && doUnderlineFirstLetter( buttonLabel, key ) )
            {
                const float letterWidth = ImGui::CalcTextSize( line.c_str(), line.c_str() + 1 ).x;
                const ImVec2 lineFrom( linePos.x, linePos.y + lineHeight );
                drawList->AddLine( lineFrom, ImVec2( lineFrom.x + letterWidth, lineFrom.y ), textColor );
            }
        }
    }

    if ( disabled )
        ImGui::EndDisabled(); // end before the tooltip !!

    setTooltipAndDisableReasonIfHovered( tooltip, disabled ? disableReason : nullptr );

    const bool keyPressed = isKeyPressed( key, considerPressedKey );

    auto res = buttonWorked( disabled, buttonClicked, keyPressed );
    if ( res )
    {
        LogUserAction( "Button (button) `{}` pressed", buttonLabel );
    }
    return res;
}

bool buttonUnique(
    const char* buttonLabel, const MR::Vector2f& buttonSize, int& value, int ownValue,
    const char* tooltip /*= nullptr*/, const char* disableReasonText /*= nullptr*/,
    const ImGuiKey key /*= ImGuiKey_None*/, const bool considerPressedKey /*= false*/ )
{
    const char* disableReason = getDisableReasonWithPermission( buttonLabel, disableReasonText );
    const bool disabled = isButtonDisabled( disableReason );
    if ( disabled )
        ImGui::BeginDisabled();

    MR::UI::ButtonCustomizationParams params;
    params.forceImGuiBackground = true;
    params.forceImguiTextColor = true;
    params.underlineFirstLetter = doUnderlineFirstLetter( buttonLabel, key );
    params.enabled = !disabled;

    const std::string actualButtonLabel = getLabelWithRemovedPermissionPart( buttonLabel );
    const MR::Vector2f actualButtonSize = getUpdatedButtonSize( buttonSize, actualButtonLabel.c_str() );
    const bool buttonClicked = MR::UI::buttonEx( actualButtonLabel.c_str(), actualButtonSize, params );

    if ( disabled )
        ImGui::EndDisabled(); // end before the tooltip !!

    setTooltipAndDisableReasonIfHovered( tooltip, disabled ? disableReason : nullptr );

    const bool keyPressed = isKeyPressed( key, considerPressedKey );
    const bool res = buttonWorked( disabled, buttonClicked, keyPressed );
    if ( res )
    {
        value = ownValue;
        LogUserAction( "Button (buttonUnique) `{}` pressed, value: {}", buttonLabel, value );
    }
    return res;
}

bool buttonIconicSvg(
    const std::string& iconLabel, const MR::Vector2f& iconSize, const char* buttonLabel, const MR::Vector2f& buttonSize,
    const char* tooltip, const char* disableReasonText, const std::optional<MR::Color>& hoverColor,
    IconVAlign iconVAlign, const ImGuiKey key, const bool considerPressedKey,
    const std::optional<MR::Color>& iconColor )
{
    return buttonIconicSvg(
        iconLabel, iconSize, buttonLabel, buttonSize,
        ButtonIconicSvgParams{
            .tooltip = tooltip,
            .disableReason = disableReasonText,
            .hoverColor = hoverColor,
            .iconVAlign = iconVAlign,
            .key = key,
            .considerPressedKey = considerPressedKey,
            .iconColor = iconColor } );
}

bool buttonIconicSvg(
    const std::string& iconLabel, const MR::Vector2f& iconSize, const char* buttonLabel, const MR::Vector2f& buttonSize,
    const ButtonIconicSvgParams& params )
{
    auto* window = ImGui::GetCurrentWindow();
    assert( window );
    if ( !window || window->SkipItems )
        return false;

    const auto& [tooltip, disableReasonText, hoverColor, iconVAlign, key, considerPressedKey, iconColor, logPress] =
        params;
    const char* disableReason = getDisableReasonWithPermission( buttonLabel, disableReasonText );
    const bool disabled = isButtonDisabled( disableReason );
    if ( disabled )
        ImGui::BeginDisabled();

    const std::string actualLabel = getLabelWithRemovedPermissionPart( buttonLabel );

    // The button itself carries the background, the id and the click; the icon and the caption are drawn
    // over it, the way MR::UI::buttonIconEx does it for the png icons.
    MR::UI::ButtonCustomizationParams buttonParams;
    buttonParams.forceImGuiBackground = true;
    buttonParams.forceImguiTextColor = true;
    buttonParams.enabled = !disabled;

    const std::string idLabel = "##" + actualLabel;
    const bool buttonClicked = MR::UI::buttonEx( idLabel.c_str(), buttonSize, buttonParams );

    // Where the button landed, asked for after it was laid out rather than worked out before: in a row
    // ImGui lifts what follows to a common baseline, and a position taken beforehand misses that by more
    // with every button of the row.
    const ImRect controlRect( ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );

    if ( hoverColor && ImGui::IsItemHovered() && !disabled )
        window->DrawList->AddRectFilled(
            controlRect.Min, controlRect.Max, hoverColor->getUInt32(), ImGui::GetStyle().FrameRounding );

    const auto& style = ImGui::GetStyle();
    const char* label = actualLabel.c_str();
    const char* labelEnd = ImGui::FindRenderedTextEnd( label );
    const bool hasCaption = labelEnd != label;

    // A caption too wide for the button goes onto more lines, broken between words: what the button leaves inside its
    // padding, less the icon beside it - the room buttonCaptionWidth sizes a button by. Same as a button with no icon
    const bool captionBesideIcon = iconVAlign == IconVAlign::Center;
    const std::vector<std::string> captionLines =
        buttonCaptionLines( actualLabel, buttonSize.x, captionBesideIcon ? iconSize.x : 0.f );
    const float lineHeight = ImGui::GetTextLineHeight();
    ImVec2 textSize( 0.f, lineHeight * float( captionLines.size() ) );
    for ( const auto& line : captionLines )
        textSize.x = std::max( textSize.x, ImGui::CalcTextSize( line.c_str() ).x );

    ImVec2 iconPos;
    ImVec2 textPos;
    if ( iconVAlign == IconVAlign::Center && !hasCaption )
    {
        // nothing to leave room for, so the icon just sits in the middle: reserving FramePadding here
        // would push an icon as wide as the button out of its own highlight
        iconPos = {
            controlRect.Min.x + ( buttonSize.x - iconSize.x ) * 0.5f,
            controlRect.Min.y + ( buttonSize.y - iconSize.y ) * 0.5f };
    }
    else if ( iconVAlign == IconVAlign::Center )
    {
        // icon and caption side by side, the pair centred as a whole
        const float spacing = style.ItemInnerSpacing.x;
        const float padding =
            std::max( ( buttonSize.x - iconSize.x - spacing - textSize.x ) * 0.5f, style.FramePadding.x );
        iconPos = { controlRect.Min.x + padding, controlRect.Min.y + ( buttonSize.y - iconSize.y ) * 0.5f };
        textPos = { iconPos.x + iconSize.x + spacing, controlRect.Min.y + ( buttonSize.y - textSize.y ) * 0.5f };
    }
    else
    {
        // icon pinned to an edge, caption centred on the opposite one; the side margin doubles as the
        // offset from the top or bottom edge
        const float margin = ( buttonSize.x - iconSize.x ) * 0.5f;
        const bool iconOnTop = iconVAlign == IconVAlign::Top;
        iconPos = {
            controlRect.Min.x + margin,
            iconOnTop ? controlRect.Min.y + margin : controlRect.Max.y - margin - iconSize.y };
        textPos = {
            controlRect.GetCenter().x - textSize.x * 0.5f,
            iconOnTop ? controlRect.Max.y - margin - textSize.y : controlRect.Min.y + margin };
    }

    // The icon keeps the colours of the file unless the caller passes one. A disabled button repaints it
    // anyway, so that it fades along with the caption instead of staying bright next to a greyed label:
    // GetColorU32 and not GetStyleColorVec4, only the former applies the alpha BeginDisabled lowered.
    std::optional<MR::Color> actualIconColor = iconColor;
    if ( actualIconColor )
    {
        // fade the given colour along with everything else: BeginDisabled has already lowered the alpha
        actualIconColor->a = uint8_t( std::lround( actualIconColor->a * ImGui::GetStyle().Alpha ) );
    }
    else if ( disabled )
    {
        const ImVec4 textColor = ImGui::ColorConvertU32ToFloat4( ImGui::GetColorU32( ImGuiCol_Text ) );
        actualIconColor = MR::Color( textColor.x, textColor.y, textColor.z, textColor.w );
    }

    // Whole pixels both ways: the icon is rasterized at this very size, and a texture landing on a
    // fractional position or stretched over a fractional rect gets resampled and looks blurry.
    const ImVec2 iconSidePx{ std::round( iconSize.x ), std::round( iconSize.y ) };
    const ImVec2 iconPosPx{ std::round( iconPos.x ), std::round( iconPos.y ) };

    // The image has to outlive the frame: the draw list keeps only its texture id, so a temporary one
    // would be deleted before the render pass. loadIconSVG keeps it in the cache.
    if ( const auto icon = loadIconSVG( PathUtils::stringToPath( iconLabel ), iconSidePx, actualIconColor ) )
    {
        window->DrawList->AddImage(
            icon->getId(), iconPosPx, ImVec2( iconPosPx.x + iconSidePx.x, iconPosPx.y + iconSidePx.y ), { 0.f, 1.f },
            { 1.f, 0.f } );
    }

    if ( hasCaption )
    {
        const auto textColor = ImGui::GetColorU32( ImGuiCol_Text );
        // beside the icon the lines start where the block does; under or over it each is centred on its own
        for ( size_t i = 0; i < captionLines.size(); ++i )
        {
            const auto& line = captionLines[i];
            const float lineWidth = ImGui::CalcTextSize( line.c_str() ).x;
            const ImVec2 linePos(
                captionBesideIcon ? textPos.x : controlRect.GetCenter().x - lineWidth * 0.5f,
                textPos.y + lineHeight * float( i ) );
            window->DrawList->AddText( linePos, textColor, line.c_str() );

            if ( i == 0 && doUnderlineFirstLetter( label, key ) )
            {
                const float letterWidth = ImGui::CalcTextSize( label, label + 1 ).x;
                const ImVec2 lineFrom( linePos.x, linePos.y + lineHeight );
                window->DrawList->AddLine( lineFrom, ImVec2( lineFrom.x + letterWidth, lineFrom.y ), textColor );
            }
        }
    }

    if ( disabled )
        ImGui::EndDisabled(); // end before the tooltip !!

    setTooltipAndDisableReasonIfHovered( tooltip, disabled ? disableReason : nullptr );

    const bool keyPressed = isKeyPressed( key, considerPressedKey );
    const bool res = buttonWorked( disabled, buttonClicked, keyPressed );
    if ( res && logPress )
        LogUserAction( "Button (buttonIconicSvg) `{}` pressed", buttonLabel );
    return res;
}

bool pushButton(
    const char* buttonLabel, const MR::Vector2f& buttonSize, bool& pushed, const char* tooltip /*= nullptr*/,
    const char* disableReasonText /*= nullptr*/, const ImGuiKey key /*= ImGuiKey_None*/,
    const bool considerPressedKey /*= false*/ )
{
    const char* disableReason = getDisableReasonWithPermission( buttonLabel, disableReasonText );
    const bool disabled = isButtonDisabled( disableReason );
    if ( disabled )
        ImGui::BeginDisabled();

    MR::UI::ButtonCustomizationParams params;
    params.forceImGuiBackground = true;
    params.forceImguiTextColor = true;
    params.underlineFirstLetter = doUnderlineFirstLetter( buttonLabel, key );
    params.enabled = !disabled;

    const std::string actualButtonLabel = getLabelWithRemovedPermissionPart( buttonLabel );
    const MR::Vector2f actualButtonSize = getUpdatedButtonSize( buttonSize, actualButtonLabel.c_str() );
    const bool buttonClicked = MR::UI::buttonEx( actualButtonLabel.c_str(), actualButtonSize, params );

    if ( disabled )
        ImGui::EndDisabled(); // end before the tooltip !!

    setTooltipAndDisableReasonIfHovered( tooltip, disabled ? disableReason : nullptr );

    const bool keyPressed = isKeyPressed( key, considerPressedKey );
    const bool res = buttonWorked( disabled, buttonClicked, keyPressed );
    if ( res )
    {
        pushed = !pushed;
        LogUserAction( "Button (pushButton) `{}` pressed, new pushed value: {}", buttonLabel, pushed );
    }
    return res;
}

/*
    makePseudoHTMLTooltip

    Displays a multi-line, partially formatted tooltip using pseudo-HTML tags.
    This function interprets a limited set of inline formatting tags:

    Supported Tags:
        <br>       - Line break (no closing tag required)
        <tab>      - Inserts 4 spaces (no closing tag required)
        <b>...</b> - Bold text using SemiBold font (requires opening and closing tag)
        <i>...</i> - Italic text using Monospace font (requires opening and closing tag)

    Behavior:
        - Tags cannot be nested. If <b> is active, encountering another <b> will not stack formatting.
        - If a formatting tag is opened, the next recognized formatting tag will cancel or replace it.
        - Formatting is font-based: SemiBold and Monospace fonts are used.
        - Inline formatting only. No structural or block-level tags.

    Restrictions:
        - No nested tags: <b><i>text</i></b> is not allowed.
        - No escaping: angle brackets in text will be parsed as tags if they match known keywords.
        - The function does not validate malformed tags.

    Example:
        makePseudoHTMLTooltip("Normal<br><b>Bold</b><br><i>Italic</i><br><tab>Indented line");

    Requires:
        Call this function immediately after drawing a hovered item.
        RibbonFontManager must provide valid font pointers for SemiBold and Monospace.
*/

// Use one consistent line height for this whole draw call
// Capturing once makes spacing stable even if fonts change mid-line
// If you want per-font line height instead, you can read it right before breaking.
void drawPseudoHTMLText( const char* input, float wrapWidth, bool wrap )
{
    const float lineStartX = ImGui::GetCursorPosX();
    const float rightEdgeX = lineStartX + wrapWidth;

    constexpr float paragraphExtraLines = 0.1f;

    const char* ptr = input;
    bool bold = false;
    bool italic = false;
    int colorsStackCount = 0;

    ImFont* semiBoldFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::SemiBold );
    ImFont* monoFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Monospace );

    bool atLineStart = true;
    float currentX = lineStartX;

    auto pushActiveFonts = [&]()
    {
        if ( bold && semiBoldFont )
            ImGui::PushFont( semiBoldFont, 0.0f /* keep current size*/ );
        if ( italic && monoFont )
            ImGui::PushFont( monoFont, 0.0f /* keep current size*/ );
    };
    auto popActiveFonts = [&]()
    {
        if ( italic && monoFont )
            ImGui::PopFont();
        if ( bold && semiBoldFont )
            ImGui::PopFont();
    };

    auto textWidth = [&]( std::string_view s ) -> float
    {
        if ( s.empty() )
            return 0.0f;
        pushActiveFonts();
        ImVec2 sz = ImGui::CalcTextSize( s.data(), s.data() + s.size(), false, wrapWidth );
        popActiveFonts();
        return sz.x;
    };
    // ensure a visual new line exists
    auto ensureNewLine = [&]()
    {
        if ( atLineStart )
        {
            // we are already at the beginning of a line,
            // to create a blank line emit an empty text item
            ImGui::TextUnformatted( "" );
            // ImGui moved us to the next visual line already
        }
        // mark that the next token starts a fresh line
        atLineStart = true;
        currentX = lineStartX;
    };

    // <br> : small break, one regular text line
    auto softBreak = [&]()
    {
        ensureNewLine();
    };

    // <p> : paragraph break, one extra blank line on top of a regular break
    auto paragraphBreak = [&]()
    {
        ensureNewLine();
        // add extra vertical gap explicitly
        ImGui::Dummy( ImVec2( 0.0f, ImGui::GetTextLineHeight() * paragraphExtraLines ) );
        // remain at the start of the next line after the dummy
        atLineStart = true;
        currentX = lineStartX;
    };

    auto styleBlock = [&]( const char* s, const char* fin )
    {
        const char* ptr = s;
        while ( ptr != fin && *ptr != '\0' )
        {
            if ( std::strncmp( ptr, "color", 5 ) == 0 )
            {
                int r, g, b;
                if ( std::sscanf( ptr, "color=rgb(%i,%i,%i)", &r, &g, &b ) > 0 )
                {
                    ImGui::PushStyleColor( ImGuiCol_Text, ImColor( r, g, b, 255 ).Value );
                    colorsStackCount++;
                }
                ptr += 5;
            }
            ptr++;
        }
    };
    auto styleBlockEnd = [&]()
    {
        if ( colorsStackCount )
            ImGui::PopStyleColor( colorsStackCount );
        colorsStackCount = 0;
    };

    auto emitTextWithWidth = [&]( std::string_view s, float w )
    {
        if ( s.empty() )
            return;
        if ( !atLineStart )
            ImGui::SameLine( 0.0f, 0.0f );
        else
            ImGui::SetCursorPosX( lineStartX );
        pushActiveFonts();
        if ( wrap )
        {
            ImGui::TextWrapped( "%s", s.data() );
        }
        else
        {
            ImGui::TextUnformatted( s.data(), s.data() + s.size() );
        }
        popActiveFonts();
        atLineStart = false;
        currentX += w;
    };

    auto emitLongTokenByChars = [&]( const std::string& token )
    {
        std::string chunk;
        float chunkW = 0.0f;
        for ( char c : token )
        {
            char buf[2] = { c, 0 };
            float cw = textWidth( std::string_view( buf, 1 ) );
            if ( !atLineStart && currentX + cw > rightEdgeX && !chunk.empty() )
            {
                emitTextWithWidth( chunk, chunkW );
                chunk.clear();
                chunkW = 0.0f;
                softBreak();
            }
            chunk.push_back( c );
            chunkW += cw;
            if ( atLineStart && ( cw > ( rightEdgeX - lineStartX ) ) )
            {
                emitTextWithWidth( chunk, chunkW );
                chunk.clear();
                chunkW = 0.0f;
                softBreak();
            }
        }
        if ( !chunk.empty() )
            emitTextWithWidth( chunk, chunkW );
    };

    auto isAllSpaces = []( const std::string& s )
    {
        if ( s.empty() )
            return false;
        for ( unsigned char c : s )
            if ( c != ' ' && c != '\t' )
                return false;
        return true;
    };

    std::string token;

    auto flushToken = [&]()
    {
        if ( token.empty() )
            return;
        if ( atLineStart && isAllSpaces( token ) )
        {
            token.clear();
            return;
        }
        float needW = textWidth( token );
        if ( !atLineStart && currentX + needW > rightEdgeX )
        {
            if ( needW > ( rightEdgeX - lineStartX ) )
            {
                emitLongTokenByChars( token );
            }
            else
            {
                softBreak();
                emitTextWithWidth( token, needW );
            }
        }
        else
        {
            emitTextWithWidth( token, needW );
        }
        token.clear();
    };

    auto pushCharTokenized = [&]( char c )
    {
        if ( c == ' ' || c == '\t' )
        {
            flushToken();
            token.assign( c == ' ' ? " " : "    " );
            flushToken();
            token.clear();
        }
        else if ( c == '\n' || c == '\r' )
        {
            flushToken();
            softBreak();
        }
        else
        {
            token.push_back( c );
        }
    };

    while ( *ptr )
    {
        if ( *ptr == '<' )
        {
            flushToken();
            if ( std::strncmp( ptr, "<br>", 4 ) == 0 )
            {
                softBreak();
                ptr += 4;
                continue;
            }
            if ( std::strncmp( ptr, "<p>", 3 ) == 0 )
            {
                paragraphBreak();
                ptr += 3;
                continue;
            }
            if ( std::strncmp( ptr, "</p>", 4 ) == 0 )
            {
                ptr += 4;
                continue;
            }
            if ( std::strncmp( ptr, "<tab>", 5 ) == 0 )
            {
                pushCharTokenized( ' ' );
                pushCharTokenized( ' ' );
                pushCharTokenized( ' ' );
                pushCharTokenized( ' ' );
                ptr += 5;
                continue;
            }
            if ( std::strncmp( ptr, "<b>", 3 ) == 0 )
            {
                bold = true;
                ptr += 3;
                continue;
            }
            if ( std::strncmp( ptr, "</b>", 4 ) == 0 )
            {
                bold = false;
                ptr += 4;
                continue;
            }
            if ( std::strncmp( ptr, "<i>", 3 ) == 0 )
            {
                italic = true;
                ptr += 3;
                continue;
            }
            if ( std::strncmp( ptr, "</i>", 4 ) == 0 )
            {
                italic = false;
                ptr += 4;
                continue;
            }
            if ( std::strncmp( ptr, "<style", 6 ) == 0 ) // there is no closing '>' to be able to parse attribute
            {
                const char* start = ptr;
                while ( *ptr != '\0' )
                {
                    if ( *ptr == '>' )
                    {
                        styleBlock( start, ptr );
                        ptr++;
                        break;
                    }
                    ptr++;
                }

                continue;
            }
            if ( std::strncmp( ptr, "</style>", 8 ) == 0 )
            {
                ptr += 8;
                styleBlockEnd();
                continue;
            }
            // unknown tag char
            pushCharTokenized( *ptr++ );
        }
        else
        {
            pushCharTokenized( *ptr++ );
        }
    }
    flushToken();
}

void drawPseudoHTMLTooltip( const char* tooltip, const float maxWidthUnscaled /*= cTooltipMaxWidthUnscaled*/ )
{
    sDrawTooltipPlate( tooltip, nullptr, {}, maxWidthUnscaled );
}

bool isCompactMode()
{
    const auto mainWindowSize = ImGui::GetMainViewport()->Size / MR::UI::scale();
    const float minWidthFullMode = MLHelpers::getConfig<float, "technical.UI.minWidthFullMode">();
    return mainWindowSize.x < minWidthFullMode;
}

void closePopup( const char* const strId )
{
    const ImGuiID id = ImGui::GetID( strId );
    const auto& stack = ImGui::GetCurrentContext()->OpenPopupStack;
    for ( int i = 0; i < stack.Size; ++i )
    {
        if ( stack[i].PopupId == id )
            return ImGui::ClosePopupToLevel( i, true );
    }
}

void separator(
    const std::string& text /*= ""*/, const bool compact /*= false*/, const std::optional<float> spacingAfter /*= {}*/ )
{
    // MeshLib tops a line up to the block spacing above as well as below; a named gap wants neither
    const bool keepWindowSpacing = compact || spacingAfter.has_value();

    if ( spacingAfter )
        ImGui::PushStyleVar(
            ImGuiStyleVar_ItemSpacing, { ImGui::GetStyle().ItemSpacing.x, *spacingAfter * MR::UI::scale() } );

    if ( keepWindowSpacing )
        MR::UI::separator( MR::UI::SeparatorParams{ .label = text, .forceImGuiSpacing = true } );
    else
        MR::UI::separator( text );

    // Empty Dummy it closes with is spaced as an item of its own; taken back under the pushed spacing,
    // which is what spaced it
    ImGui::SetCursorPosY( ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y );

    if ( spacingAfter )
        ImGui::PopStyleVar();
}

void drawTabBarUnderline( const ImU32 lineColor, const ImU32 accentColor, const float thickness )
{
    if ( thickness <= 0.f )
        return;

    ImGuiTabBar* tabBar = ImGui::GetCurrentTabBar();
    if ( !tabBar )
        return;

    // Under the bar, not inside it, so that a tab keeps the whole of its height; and across the bar, not
    // the window, which is where ImGui would put it - half the window padding wider on either side
    const float y = tabBar->BarRect.Max.y;
    ImDrawList* drawList = ImGui::GetCurrentWindow()->DrawList;
    drawList->AddRectFilled(
        ImVec2( tabBar->BarRect.Min.x, y ), ImVec2( tabBar->BarRect.Max.x, y + thickness ), lineColor );

    if ( !tabBar->SelectedTabId )
        return;

    const ImGuiTabItem* tab = ImGui::TabBarFindTabByID( tabBar, tabBar->SelectedTabId );
    if ( !tab )
        return;

    // Where TabItemEx placed this tab, kept inside the bar in case it has been scrolled out of it
    const float x1 =
        std::max( tabBar->BarRect.Min.x + IM_TRUNC( tab->Offset - tabBar->ScrollingAnim ), tabBar->BarRect.Min.x );
    const float x2 = std::min( x1 + tab->Width, tabBar->BarRect.Max.x );
    if ( x2 <= x1 )
        return;

    drawList->AddRectFilled( ImVec2( x1, y ), ImVec2( x2, y + thickness ), accentColor );
}

void setTooltipIfHovered( const char* tooltip, const float maxWidthUnscaled /*= cTooltipMaxWidthUnscaled*/ )
{
    sDrawTooltipPlate( tooltip, nullptr, {}, maxWidthUnscaled );
}

void tooltipIfHovered( const std::function<void()>& drawContent )
{
    if ( !drawContent || ImGui::IsItemActive() )
        return;
    // An image has no id and ImGui never hovers it, so its rect is asked too, as infoImage does
    const bool hovered = ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) ||
        ( ImGui::IsWindowHovered( ImGuiHoveredFlags_RootAndChildWindows ) &&
          ImGui::IsMouseHoveringRect( ImGui::GetItemRectMin(), ImGui::GetItemRectMax() ) );
    if ( !hovered )
        return;

    // Viewport of item's window, as for text tooltips: a plugin dragged out lives in a window of its own
    ImGui::SetNextWindowViewport( ImGui::GetWindowViewport()->ID );
    ImGui::BeginTooltip();
    drawContent();
    ImGui::EndTooltip();
}

void setTooltipAndDisableReasonIfHovered( const char* tooltip, const char* disableReason )
{
    sDrawTooltipPlate( tooltip, disableReason, "EnabledTooltip", cTooltipMaxWidthUnscaled );
}

void setDisabledTooltipIfHovered( const char* tooltip )
{
    sDrawTooltipPlate( tooltip, nullptr, "DisabledTooltip", cTooltipMaxWidthUnscaled );
}

void setEnabledTooltipIfHovered( const char* tooltip )
{
    sDrawTooltipPlate( tooltip, nullptr, "EnabledTooltip", cTooltipMaxWidthUnscaled );
}

bool tableRowSelectable( const char* label, const bool selected )
{
    return selectable( label, selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap );
}

bool plainButton( const char* label, const ImVec2& size, const char* testEngineName )
{
    const bool simulatedClick = sRegisterTestEngineButton( testEngineName ? testEngineName : label );
    const bool pressed = ImGui::Button( label, size );
    return pressed || simulatedClick;
}

bool selectable( const char* label, const bool selected, const ImGuiSelectableFlags flags, const ImVec2& size )
{
    const bool simulatedClick = sRegisterTestEngineButton( label, ( flags & ImGuiSelectableFlags_Disabled ) != 0 );
    const bool pressed = ImGui::Selectable( label, selected, flags, size );
    return pressed || simulatedClick;
}

bool invisibleButton( const char* id, const ImVec2& size, const char* testEngineName )
{
    const bool simulatedClick = sRegisterTestEngineButton( testEngineName ? testEngineName : id );
    const bool pressed = ImGui::InvisibleButton( id, size );
    return pressed || simulatedClick;
}

bool collapsingHeader( const char* label, const ImGuiTreeNodeFlags flags )
{
    // the open state goes to ImGui before the header is drawn, and the drawn state goes back to the test engine
    if ( const auto simulatedOpen = MR::UI::TestEngine::createValueTentative<bool>( label ) )
        ImGui::SetNextItemOpen( *simulatedOpen );
    const bool open = ImGui::CollapsingHeader( label, flags );
    (void)MR::UI::TestEngine::createValue( label, open, false, true );
    return open;
}

void tableCellText( const std::string& text )
{
    const bool clipped = ImGui::CalcTextSize( text.c_str() ).x > ImGui::GetContentRegionAvail().x;
    ImGui::Text( "%s", text.c_str() );
    if ( clipped )
        setEnabledTooltipIfHovered( text.c_str() );
}

void tooltipAtCursor( const char* tooltip )
{
    if ( !tooltip || *tooltip == '\0' )
        return;
    // over the scene, which is in the main window
    sTooltipPlate( tooltip, nullptr, "EnabledTooltip", cTooltipMaxWidthUnscaled, ImGui::GetMainViewport()->ID );
}

void distanceTooltipAtCursor( const float millimetres )
{
    const std::string text = Utils::Strings::roundToString(
        millimetres, " " + std::string( s_tr( "mm" ) ), DataModel::precisionTranslationDefault() );
    tooltipAtCursor( text.c_str() );
}

bool imagePushButton(
    const char* id, const MR::Vector2f& imageSize, const bool pushed, const bool hovered,
    const std::filesystem::path& offIcon, const std::filesystem::path& onIcon, const ImVec4& hoverColor )
{
    const auto image = loadIconSVG( pushed ? onIcon : offIcon, ImVec2( imageSize.x, imageSize.y ) );
    if ( !image )
        return false;

    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2( 0, 0 ) );
    ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 0.f );
    ImGui::PushStyleColor( ImGuiCol_Button, MR::Color::transparent() );
    ImGui::PushStyleColor( ImGuiCol_ButtonHovered, MR::Color::transparent() );
    ImGui::PushStyleColor( ImGuiCol_ButtonActive, MR::Color::transparent() );

    const ImVec4 tint = hovered ? hoverColor : ImVec4( 1, 1, 1, 1 );

    // flipped the way MeshLib's ImGui::Image( const MR::ImGuiImage& ) draws every image, svg among them
    const bool simulatedClick = sRegisterTestEngineButton( id );
    const bool res =
        ImGui::ImageButton(
            id, image->getImTextureId(), imageSize, ImVec2( 0, 1 ), ImVec2( 1, 0 ), ImVec4( 0, 0, 0, 0 ), tint ) ||
        simulatedClick;

    MLHELPERS_FINALLY( ImGui::PopStyleVar(2); );
    MLHELPERS_FINALLY( ImGui::PopStyleColor(3); );

    if ( res )
    {
        LogUserAction( "Button (imagePushButton) `{}` pressed, new pushed value: {}", id, pushed );
    }

    return res;
};

void setItemTooltip( const char* label, const ImU32 color )
{
    if ( label && *label != '\0' && ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) )
    {
        ImGui::PushStyleColor( ImGuiCol_Text, color );
        ImGui::SetTooltip( "%s", label );
        ImGui::PopStyleColor();
    }
}

std::shared_ptr<int> setItemDisable( std::string reason /*= {}*/, std::string tooltip /*= {}*/ )
{
    ImGui::PushItemFlag( ImGuiItemFlags_Disabled, true );
    ImGui::PushStyleVar( ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.33f );
    return std::shared_ptr<int>(
        new int( 0 ),
        [reason = std::move( reason ), tooltip = std::move( tooltip )]( int* ptr )
        {
            delete ptr;
            ImGui::PopItemFlag();
            ImGui::PopStyleVar();
            setTooltipAndDisableReasonIfHovered( tooltip.c_str(), reason.c_str() );
        } );
}

std::shared_ptr<int> setItemHoverable( std::string tooltip )
{
    return std::shared_ptr<int>(
        new int( 0 ),
        [tooltip = std::move( tooltip )]( int* ptr )
        {
            delete ptr;
            if ( !tooltip.empty() )
            {
                setEnabledTooltipIfHovered( tooltip.c_str() );
            }
        } );
}

std::shared_ptr<int> setItemEnablement( const bool enable )
{
    return enable ? std::shared_ptr<int>() : setItemDisable();
}

std::shared_ptr<int> setItemEnablement( std::string disableReason /*= {}*/ )
{
    return !disableReason.empty() ? setItemDisable( std::move( disableReason ) ) : std::shared_ptr<int>();
}

std::shared_ptr<int> setItemHoverabilityAndEnablement( std::string tooltip, std::string disableReason )
{
    return !disableReason.empty() ? setItemDisable( std::move( disableReason ), std::move( tooltip ) )
                                  : setItemHoverable( std::move( tooltip ) );
}

bool fitsOnSameLine( const char* nextLabel )
{
    const auto& style = ImGui::GetStyle();
    const float nextWidth = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize( nextLabel ).x;
    const float nextX = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + style.ItemSpacing.x;
    return nextX + nextWidth <= ImGui::GetContentRegionMax().x;
}

void sameLineInRightHalf( const char* nextLabel )
{
    const auto& style = ImGui::GetStyle();
    const float windowPosX = ImGui::GetWindowPos().x;
    const float rowStartX = ImGui::GetItemRectMin().x - windowPosX;
    const float rowEndX = ImGui::GetContentRegionMax().x;
    const float rightHalfX =
        rowStartX + std::floor( ( rowEndX - rowStartX - style.ItemSpacing.x ) * 0.5f ) + style.ItemSpacing.x;
    const float afterLastX = ImGui::GetItemRectMax().x - windowPosX + style.ItemSpacing.x;
    const float nextWidth = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize( nextLabel ).x;
    // From the middle of the row; a caption too long to end before the right edge from there moves it left as far as
    // it has to, but never closer to the last item than the spacing - only then is the row given up
    const float nextX = std::max( std::min( rightHalfX, rowEndX - nextWidth ), afterLastX );
    if ( nextX + nextWidth <= rowEndX )
        ImGui::SameLine( nextX );
}

float calcItemWidth( int itemsNumInRow /*= 1*/ )
{
    if ( itemsNumInRow < 1 )
        itemsNumInRow = 1;

    const auto& style = ImGui::GetStyle();

    // padding actually is a part of the UI-element
    float w = ImGui::GetContentRegionAvail().x - ( itemsNumInRow - 1 ) * style.ItemSpacing.x;
    w = std::floor( w );
    if ( w < 0 )
        w = 0.f;
    return w / itemsNumInRow;
}

void alignItemToRowCenter( const float rowHeight, const float itemHeight )
{
    ImGui::SetCursorPosY( ImGui::GetCursorPosY() + std::max( 0.f, ( rowHeight - itemHeight ) * 0.5f ) );
}

void icon( const std::string& iconFile, const float heightUnscaled, const std::optional<MR::Color>& color /*= {}*/ )
{
    const ImVec2 nativeSize = getSVGNativeSize( getSvgFileByNameFromResource( iconFile ) )
                                  .value_or( ImVec2( heightUnscaled, heightUnscaled ) );
    const float height = heightUnscaled * MR::UI::scale();
    const ImVec2 iconSize{ std::round( height * nativeSize.x / nativeSize.y ), std::round( height ) };

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    if ( const auto image = loadIconSVG( iconFile, iconSize, color ) )
        ImGui::GetCurrentWindow()->DrawList->AddImage(
            image->getId(), pos, { pos.x + iconSize.x, pos.y + iconSize.y }, { 0.f, 1.f }, { 1.f, 0.f } );
    ImGui::Dummy( iconSize );
}

float calcButtonWidth(
    const std::string& caption, const float extraWidth /*= 0.f*/, const std::string& styleName /*= "ButtonBaseStyle"*/ )
{
    // Measured in the font the button writes in, which is the SemiBold of its own style
    HelpersUI::WithStyle buttonStyle( styleName );
    const std::string shown = getLabelWithRemovedPermissionPart( caption.c_str() );
    return ImGui::CalcTextSize( shown.c_str(), nullptr, true ).x + extraWidth + 2.f * ImGui::GetStyle().FramePadding.x;
}

std::vector<float> calcButtonColumnWidths(
    const std::vector<std::string>& captions, const std::vector<float>& extraWidths /*= {}*/,
    const std::string& styleName /*= "ButtonBaseStyle"*/ )
{
    // Measured in the font a button writes in and not in the font of the dialog around it: every role is
    // SemiBold, which is the wider of the two, and a caption worked out in the plain one comes up short.
    HelpersUI::WithStyle buttonStyle( styleName );
    const auto& style = ImGui::GetStyle();
    const float cellPadding = 2.f * style.CellPadding.x;

    // A caption as the button shows it: without the permission part and what follows "##"
    std::vector<std::pair<float, size_t>> required( captions.size() );
    for ( size_t i = 0; i < captions.size(); ++i )
    {
        const std::string caption = getLabelWithRemovedPermissionPart( captions[i].c_str() );
        const float textWidth = ImGui::CalcTextSize( caption.c_str(), nullptr, true ).x;
        const float extra = i < extraWidths.size() ? extraWidths[i] : 0.f;
        required[i] = { textWidth + extra + 2.f * style.FramePadding.x, i };
    }
    // The widest first: each one that does not fit the share takes its width out of what the rest divide
    std::sort( required.begin(), required.end(), []( const auto& a, const auto& b ) { return a.first > b.first; } );

    // The table is drawn with ImGuiTableFlags_NoPadOuterX, so the padding stands between the columns only
    std::vector<float> widths( captions.size() );
    size_t left = captions.size();
    float region = ImGui::GetContentRegionAvail().x - cellPadding * float( left - 1 );
    for ( const auto& [width, index] : required )
    {
        widths[index] = std::max( width, region / float( left ) );
        region -= widths[index];
        --left;
    }
    return widths;
}

void pseudoButton( const char text[], const ImU32 frameColor, const ImVec2& size )
{
    // Only frame!
    ImGui::PushStyleColor( ImGuiCol_Button, ImGui::GetColorU32( ImVec4() ) );
    ImGui::PushStyleColor( ImGuiCol_ButtonActive, ImGui::GetColorU32( ImVec4() ) );
    ImGui::PushStyleColor( ImGuiCol_ButtonHovered, ImGui::GetColorU32( ImVec4() ) );
    ImGui::PushStyleColor( ImGuiCol_Border, frameColor );
    ImGui::Button( text, size );
    ImGui::PopStyleColor( 4 );
}

bool checkPermission( const char* label )
{
    std::string_view winNameView = label;
    if ( auto posStart = winNameView.find( PERMISSION_PREFIX, 0 ); posStart != std::string_view::npos )
    {
        posStart += PERMISSION_PREFIX_SIZE;
        if ( const auto posEnd = winNameView.find( "]", posStart ); posEnd != std::string_view::npos )
            return Permissions::isPermissionAvailable(
                std::string( winNameView.substr( posStart, posEnd - posStart ) ) );
    }
    return true;
}

std::string truncateText( const std::string& text, float truncatedWidth, bool ellipsisInTheMiddle )
{
    std::string truncatedText = text;
    const float textWdth = ImGui::CalcTextSize( text.c_str(), nullptr, true ).x;

    static const std::string ellipsis = "...";
    const float ellipsisWidth = ImGui::CalcTextSize( ellipsis.c_str() ).x;

    if ( textWdth > truncatedWidth )
    {
        if ( !ellipsisInTheMiddle )
        {
            // add ellipsises at the end of the string
            size_t visibleChars = 0;
            for ( size_t i = 0; i < text.size(); i++ )
            {
                const float current_width = ImGui::CalcTextSize( text.substr( 0, i ).c_str(), nullptr, true ).x;
                if ( current_width + ellipsisWidth > truncatedWidth )
                {
                    break;
                }

                visibleChars = i;
            }

            truncatedText = ( text.substr( 0, visibleChars ) + ellipsis ).c_str();
        }
        else
        {
            // add ellipsises in the middle
            size_t visibleChars = text.size() / 2;
            auto form_string = [&text]( size_t offset )
            {
                return text.substr( 0, offset ) + ellipsis + text.substr( text.size() - offset, offset );
            };

            do
            {
                truncatedText = form_string( visibleChars );

                const float currentWidth = ImGui::CalcTextSize( truncatedText.c_str(), nullptr, true ).x;
                if ( currentWidth <= truncatedWidth )
                {
                    break;
                }
                visibleChars--;
            }
            while ( visibleChars > 0 && truncatedText.size() > ellipsis.size() );
        }
    }

    return truncatedText;
}

// ---------------------------------------------------------------------------
// Mobile browser text input
// ---------------------------------------------------------------------------

#ifdef __EMSCRIPTEN__

namespace MobileTextFormImpl
{

std::mutex g_mtx;
std::unordered_map<int, std::function<void( std::optional<std::string> )>> g_callbacks;
std::atomic<int> g_nextId{ 1 };

void deliverResult( int id, std::optional<std::string> value )
{
    std::function<void( std::optional<std::string> )> cb;
    {
        std::lock_guard lock( g_mtx );
        auto it = g_callbacks.find( id );
        if ( it == g_callbacks.end() )
            return;
        cb = std::move( it->second );
        g_callbacks.erase( it );
    }
    MR::CommandLoop::appendCommand(
        [cb = std::move( cb ), v = std::move( value )]() mutable
        {
            cb( std::move( v ) );
            // Buffer written by the callback is otherwise not visible until the
            // next input event (e.g. mouse move) — force a couple of redraw
            // frames so the field updates immediately after the modal closes.
            MR::getViewerInstance().incrementForceRedrawFrames( 2 );
        },
        MR::CommandLoop::StartPosition::AfterWindowAppear );
}

// Palette read from the "MobileTextForm" style block in SmileInspectorStyles.json,
// with fallbacks matching the previous hardcoded values so the modal still looks
// sensible if the style entry is missing (e.g. old styles JSON).
struct Palette
{
    std::string overlayBg; // dim behind card
    std::string cardBg; // card fill
    std::string text; // title / labels
    std::string inputBg; // input/textarea fill
    std::string inputBorder; // input/textarea border
    std::string btnCancel; // Cancel button fill
    std::string btnOk; // OK button fill
};

std::string toCssHex( MR::Color c )
{
    char buf[16];
    std::snprintf( buf, sizeof( buf ), "#%02X%02X%02X%02X", c.r, c.g, c.b, c.a );
    return buf;
}

Palette resolvePalette()
{
    Palette p{
        "#0000008C", // ~rgba(0,0,0,0.55)
        "#23262CFF", "#EEEEEEFF", "#1A1C20FF", "#4A4F57FF", "#3A3F47FF", "#3B82F6FF",
    };
    auto style = HelpersUI::StyleManager::instance().getStyle( "MobileTextForm" );
    if ( !style )
        return p;
    if ( auto c = style->tryGetImGuiColor( ImGuiCol_PopupBg ) )
        p.overlayBg = toCssHex( *c );
    if ( auto c = style->tryGetImGuiColor( ImGuiCol_WindowBg ) )
        p.cardBg = toCssHex( *c );
    if ( auto c = style->tryGetImGuiColor( ImGuiCol_Text ) )
        p.text = toCssHex( *c );
    if ( auto c = style->tryGetImGuiColor( ImGuiCol_FrameBg ) )
        p.inputBg = toCssHex( *c );
    if ( auto c = style->tryGetImGuiColor( ImGuiCol_Border ) )
        p.inputBorder = toCssHex( *c );
    if ( auto c = style->tryGetImGuiColor( ImGuiCol_Button ) )
        p.btnCancel = toCssHex( *c );
    if ( auto c = style->tryGetImGuiColor( ImGuiCol_ButtonActive ) )
        p.btnOk = toCssHex( *c );
    return p;
}

} // namespace MobileTextFormImpl

bool isMobileBrowser()
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"
    // clang-format off
    static const bool cached = []
    {
        return bool( EM_ASM_INT( return ( typeof is_mobile === "function" && is_mobile() ) ? 1 : 0 ) );
    }();
    // clang-format on
#pragma clang diagnostic pop
    return cached;
}

bool openMobileTextForm( const MobileTextFormOptions& opts, std::function<void( std::optional<std::string> )> callback )
{
    if ( !isMobileBrowser() || !callback )
        return false;

    const int id = MobileTextFormImpl::g_nextId.fetch_add( 1 );
    {
        std::lock_guard lock( MobileTextFormImpl::g_mtx );
        MobileTextFormImpl::g_callbacks.emplace( id, std::move( callback ) );
    }

    const auto palette = MobileTextFormImpl::resolvePalette();

    // Lazily builds a singleton overlay <div> and reuses it on subsequent calls.
    // Palette is reapplied on every call so a live theme change is picked up.
    // The user-gesture caveat on iOS is documented in the header — nothing we
    // can do here to work around it because ImGui delivers the click a frame late.
    //
    // Below: `// clang-format off` + `#pragma clang diagnostic ignored`
    // are load-bearing. The C preprocessor tokenises the EM_ASM body:
    //   - single-quoted 'x' becomes a (multi)char literal; empty '' is a hard
    //     error under -Winvalid-pp-token, so JS strings MUST be double-quoted.
    //   - `$0..$N` trigger -Wdollar-in-identifier-extension.
    // A running formatter would happily re-break `===` into `== =` and undo
    // the quote change; the clang-format-off pair blocks that.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"
    // clang-format off
    EM_ASM({
        var id = $0;
        var title = UTF8ToString($1);
        var initial = UTF8ToString($2);
        var placeholder = UTF8ToString($3);
        var okLabel = UTF8ToString($4);
        var cancelLabel = UTF8ToString($5);
        var multiline = !!$6;
        var colOverlayBg   = UTF8ToString($7);
        var colCardBg      = UTF8ToString($8);
        var colText        = UTF8ToString($9);
        var colInputBg     = UTF8ToString($10);
        var colInputBorder = UTF8ToString($11);
        var colBtnCancel   = UTF8ToString($12);
        var colBtnOk       = UTF8ToString($13);
        if (!okLabel) okLabel = "OK";
        if (!cancelLabel) cancelLabel = "Cancel";

        var finish = function(ok, value) {
            // Blur the input BEFORE hiding: on mobile the OS keyboard stays
            // open as long as any input holds focus, and re-tapping our
            // ImGui field would otherwise not raise it again. Also hand
            // focus back to the canvas so subsequent taps go to ImGui.
            var input = document.getElementById("si-mtx-input");
            if (input) input.blur();
            var canvas = document.getElementById("canvas");
            if (canvas) { try { canvas.focus(); } catch (_) {} }
            var overlay = document.getElementById("si-mtx-overlay");
            if (overlay) overlay.style.display = "none";
            // Restore what we did when the modal opened: put back the
            // property values and reattach the direct listeners we removed.
            // addEventListener with the same func+capture is a spec no-op if
            // the listener is already registered, so this is safe whether the
            // shell had them attached or not.
            if (typeof window._siMtxSavedKD !== "undefined" && typeof GLFW !== "undefined" && GLFW) {
                GLFW.onKeydown  = window._siMtxSavedKD;
                GLFW.onKeyPress = window._siMtxSavedKP;
                GLFW.onKeyup    = window._siMtxSavedKU;
                try {
                    window.addEventListener("keydown",  window._siMtxSavedKD, true);
                    window.addEventListener("keypress", window._siMtxSavedKP, true);
                    window.addEventListener("keyup",    window._siMtxSavedKU, true);
                } catch (_) {}
                delete window._siMtxSavedKD;
                delete window._siMtxSavedKP;
                delete window._siMtxSavedKU;
            }
            try {
                Module.ccall(
                    "emsMobileTextFormResult", "void",
                    ["number", "string", "number"],
                    [id, ok ? (value || "") : "", ok ? 1 : 0]);
            } catch (e) {
                console.error("[MobileTextForm] callback error:", e);
            }
        };

        // Emscripten's GLFW backend attaches a capture-phase keydown listener
        // on window that preventDefault()s most keys (Backspace, arrows, Enter).
        // Because it runs in the capture phase *before* the <textarea>, we
        // cannot beat it with a listener on the input.
        //
        // The shell's removeKeyboardEvents() helper is not reliable — it is
        // guarded by a `keyboardEventsArePresent` flag that other popups may
        // have already flipped, and it removes by function reference which
        // won't match if the shell re-wrapped the callback.
        //
        // The bulletproof workaround is to monkey-patch the underlying
        // GLFW.onKeydown/onKeyPress/onKeyup to no-ops for the duration of the
        // modal. The listener reference on window stays valid, but the body
        // does nothing, so no preventDefault fires and the <textarea> gets
        // its native Backspace/arrows/Enter behavior. Originals are restored
        // in finish() below.
        // Emscripten's GLFW library attaches `GLFW.onKeydown` directly on
        // window (capture phase) at startup. Its body preventDefault()s
        // Backspace and Tab specifically (see comment in the Emscripten output:
        // "cannot call preventDefault on all keydown events otherwise
        // onKeyPress will not get called"). Because the listener captured the
        // arrow-function reference, reassigning `GLFW.onKeydown = noop` does
        // NOT change what the listener runs — we must actually detach it via
        // removeEventListener with the original reference, and re-attach in
        // finish() below.
        //
        // Property assignment is kept as a defense-in-depth for builds where
        // reset_events.js's `overrideKeyDown` wrapper is installed (it does
        // property lookup at call time; noop kills that path too).
        //
        // Re-entrance guard: if `_siMtxSavedKD` is already set, some prior
        // open didn't run finish() yet — do NOT overwrite the true originals
        // with our noops.
        //
        // Note: originals are stashed as three separate globals rather than
        // one object literal — the C preprocessor does not protect commas
        // inside `{}` when tokenising EM_ASM's body, so a nested
        // `{ a: X, b: Y }` breaks the compile.
        if (typeof window._siMtxSavedKD === "undefined" && typeof GLFW !== "undefined" && GLFW) {
            window._siMtxSavedKD = GLFW.onKeydown;
            window._siMtxSavedKP = GLFW.onKeyPress;
            window._siMtxSavedKU = GLFW.onKeyup;
            var noop = function () {};
            GLFW.onKeydown = noop;
            GLFW.onKeyPress = noop;
            GLFW.onKeyup = noop;
            try {
                window.removeEventListener("keydown",  window._siMtxSavedKD, true);
                window.removeEventListener("keypress", window._siMtxSavedKP, true);
                window.removeEventListener("keyup",    window._siMtxSavedKU, true);
            } catch (_) {}
        }

        // Build the DOM once; subsequent calls just show the existing overlay.
        var overlay = document.getElementById("si-mtx-overlay");
        if (!overlay) {
            overlay = document.createElement("div");
            overlay.id = "si-mtx-overlay";
            var card = document.createElement("div");
            card.id = "si-mtx-card";
            var titleEl = document.createElement("div");
            titleEl.id = "si-mtx-title";
            var slot = document.createElement("div");
            slot.id = "si-mtx-slot";
            var btnRow = document.createElement("div");
            btnRow.id = "si-mtx-btnrow";
            var cancelBtn = document.createElement("button");
            cancelBtn.id = "si-mtx-cancel";
            var okBtn = document.createElement("button");
            okBtn.id = "si-mtx-ok";
            btnRow.appendChild(cancelBtn);
            btnRow.appendChild(okBtn);
            card.appendChild(titleEl);
            card.appendChild(slot);
            card.appendChild(btnRow);
            overlay.appendChild(card);
            document.body.appendChild(overlay);
        } else {
            overlay.style.display = "flex";
        }

        // Apply palette every call — cheap, and picks up theme changes.
        document.getElementById("si-mtx-overlay").style.cssText =
            "position:fixed;left:0;top:0;right:0;bottom:0;" +
            "background:" + colOverlayBg + ";z-index:2147483000;" +
            "display:flex;align-items:center;justify-content:center;" +
            "font-family:-apple-system,Roboto,sans-serif;";
        document.getElementById("si-mtx-card").style.cssText =
            "background:" + colCardBg + ";color:" + colText + ";" +
            "padding:16px;border-radius:12px;width:92vw;max-width:520px;" +
            "box-shadow:0 10px 30px rgba(0,0,0,0.5);" +
            "display:flex;flex-direction:column;gap:12px;";
        document.getElementById("si-mtx-title").style.cssText =
            "font-size:16px;font-weight:600;";
        document.getElementById("si-mtx-btnrow").style.cssText =
            "display:flex;gap:8px;justify-content:flex-end;";
        document.getElementById("si-mtx-cancel").style.cssText =
            "padding:10px 16px;border:0;border-radius:8px;" +
            "background:" + colBtnCancel + ";color:" + colText + ";font-size:15px;";
        document.getElementById("si-mtx-ok").style.cssText =
            "padding:10px 16px;border:0;border-radius:8px;" +
            "background:" + colBtnOk + ";color:#fff;font-size:15px;font-weight:600;";

        var titleEl = document.getElementById("si-mtx-title");
        titleEl.textContent = title || "";
        titleEl.style.display = title ? "block" : "none";

        var slot = document.getElementById("si-mtx-slot");
        slot.innerHTML = "";
        var input;
        var inputBaseCss =
            "width:100%;box-sizing:border-box;" +
            "border-radius:8px;border:1px solid " + colInputBorder + ";" +
            "background:" + colInputBg + ";color:" + colText + ";font-size:16px;";
        if (multiline) {
            input = document.createElement("textarea");
            input.rows = 5;
            input.style.cssText = inputBaseCss + "padding:10px;resize:vertical;";
        } else {
            input = document.createElement("input");
            input.type = "text";
            input.style.cssText = inputBaseCss + "padding:12px;";
        }
        input.id = "si-mtx-input";
        input.value = initial || "";
        input.placeholder = placeholder || "";
        input.autocapitalize = "sentences";
        input.autocomplete = "off";
        slot.appendChild(input);

        var okBtn = document.getElementById("si-mtx-ok");
        okBtn.textContent = okLabel;
        okBtn.onclick = function() { finish(true, input.value); };
        var cancelBtn = document.getElementById("si-mtx-cancel");
        cancelBtn.textContent = cancelLabel;
        cancelBtn.onclick = function() { finish(false, ""); };

        if (!multiline) {
            input.onkeydown = function(ev) {
                if (ev.key === "Enter") {
                    ev.preventDefault();
                    finish(true, input.value);
                } else if (ev.key === "Escape") {
                    ev.preventDefault();
                    finish(false, "");
                }
            };
        }

        setTimeout(function() {
            try { input.focus(); if (!multiline) input.select(); } catch (_) {}
        }, 0);
    },
        id,
        opts.title.c_str(),
        opts.initialValue.c_str(),
        opts.placeholder.c_str(),
        opts.okLabel.c_str(),
        opts.cancelLabel.c_str(),
        opts.multiline ? 1 : 0,
        palette.overlayBg.c_str(),
        palette.cardBg.c_str(),
        palette.text.c_str(),
        palette.inputBg.c_str(),
        palette.inputBorder.c_str(),
        palette.btnCancel.c_str(),
        palette.btnOk.c_str());
    // clang-format on
#pragma clang diagnostic pop

    return true;
}

#else // !__EMSCRIPTEN__

bool isMobileBrowser()
{
    return false;
}

bool openMobileTextForm( const MobileTextFormOptions&, std::function<void( std::optional<std::string> )> )
{
    return false;
}

#endif // __EMSCRIPTEN__

TextFieldResult inputTextField(
    const char* id, const char* hint, std::string& value, const MR::Vector2f& sizeScaled, bool* shownPassword )
{
    const auto& style = ImGui::GetStyle();
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 max{ min.x + sizeScaled.x, min.y + sizeScaled.y };
    const float eyeWidth = shownPassword ? sizeScaled.y : 0.f; // a square at the right end of the field

    const std::string label = std::string( "##" ) + id;

    // the field is drawn by hand to carry the hint inside it, so the input itself keeps no ground
    auto& drawList = *ImGui::GetWindowDrawList();
    drawList.AddRectFilled( min, max, ImGui::GetColorU32( ImGuiCol_FrameBg ), style.FrameRounding );
    if ( style.FrameBorderSize > 0.f )
        drawList.AddRect(
            min, max, ImGui::GetColorU32( ImGuiCol_Border ), style.FrameRounding, ImDrawFlags_None,
            style.FrameBorderSize );

    ImGui::PushStyleColor( ImGuiCol_FrameBg, IM_COL32_BLACK_TRANS );
    ImGui::PushStyleColor( ImGuiCol_FrameBgHovered, IM_COL32_BLACK_TRANS );
    ImGui::PushStyleColor( ImGuiCol_FrameBgActive, IM_COL32_BLACK_TRANS );
    ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 0.0f );
    // the padding of the caller sets the text in from the left, the top one centres it in the field
    ImGui::PushStyleVar(
        ImGuiStyleVar_FramePadding, ImVec2( style.FramePadding.x, ( sizeScaled.y - ImGui::GetFontSize() ) * 0.5f ) );

    ImGui::SetCursorScreenPos( min );
    ImGui::SetNextItemWidth( sizeScaled.x - eyeWidth );
    const ImGuiInputTextFlags flags =
        ( shownPassword && !*shownPassword ) ? ImGuiInputTextFlags_Password : ImGuiInputTextFlags_None;

    TextFieldResult result;
    result.changed = ImGui::InputTextWithHint( label.c_str(), hint, &value, flags );
    result.active = ImGui::IsItemActive();

    ImGui::PopStyleVar( 2 );
    ImGui::PopStyleColor( 3 );

    if ( shownPassword )
    {
        const ImVec2 eyeMin{ max.x - eyeWidth, min.y };
        ImGui::SetCursorScreenPos( eyeMin );
        const std::string eyeId = label + "Eye";
        if ( invisibleButton( eyeId.c_str(), ImVec2( eyeWidth, sizeScaled.y ) ) )
            *shownPassword = !*shownPassword;
        const bool hovered = ImGui::IsItemHovered();
        if ( hovered )
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        // the shape says what the state is, so the colour says only where the cursor is
        const ImVec4 eyeColor = ImGui::GetStyleColorVec4( hovered ? ImGuiCol_Text : ImGuiCol_TextDisabled );
        sEye(
            { eyeMin.x + eyeWidth * 0.5f, min.y + sizeScaled.y * 0.5f },
            MR::Color( eyeColor.x, eyeColor.y, eyeColor.z, eyeColor.w ), *shownPassword );
    }

    // the next item starts under the field, wherever the widgets above left the cursor
    ImGui::SetCursorScreenPos( { min.x, max.y } );
    ImGui::Dummy( ImVec2( 0.f, 0.f ) );

    result.min = min;
    result.max = max;
    return result;
}

std::vector<std::string> splitTextToWidth( const std::string& text, const float maxWidth )
{
    std::vector<std::string> res;
    std::stringstream lines( text );
    std::string line;
    while ( std::getline( lines, line ) )
    {
        std::stringstream ss( line );
        std::string str;
        std::string word;
        while ( ss >> word )
        {
            if ( str.empty() )
                str = word;
            else if ( ImGui::CalcTextSize( ( str + ' ' + word ).c_str() ).x > maxWidth )
            {
                res.push_back( std::move( str ) );
                str = word;
            }
            else
                str += ' ' + word;
        }
        res.push_back( std::move( str ) );
    }
    return res;
}

std::vector<std::string> buttonCaptionLines(
    const std::string& buttonLabel, const float buttonWidth, const float iconWidth /*= 0.f*/ )
{
    const char* label = buttonLabel.c_str();
    const std::string caption( label, ImGui::FindRenderedTextEnd( label ) );
    if ( caption.empty() )
        return {};
    const auto& style = ImGui::GetStyle();
    const float icon = iconWidth > 0.f ? iconWidth + style.ItemInnerSpacing.x : 0.f;
    const float room = buttonWidth - icon - 2.f * style.FramePadding.x;
    if ( room <= 0.f )
        return { caption };
    return splitTextToWidth( caption, room );
}

float buttonCaptionWidth( const std::vector<std::string>& captionLines, const float iconWidth /*= 0.f*/ )
{
    float widest = 0.f;
    for ( const auto& line : captionLines )
        widest = std::max( widest, ImGui::CalcTextSize( line.c_str() ).x );
    const auto& style = ImGui::GetStyle();
    const float icon = iconWidth > 0.f ? iconWidth + style.ItemInnerSpacing.x : 0.f;
    return widest + icon + 2.f * style.FramePadding.x;
}

void inputText( const std::string& text, float maxWidth, const std::optional<MR::Color>& color )
{
    for ( const auto& str : splitTextToWidth( text, maxWidth ) )
    {
        if ( color )
            ImGui::TextColored(
                { color->r / 255.f, color->g / 255.f, color->b / 255.f, color->a / 255.f }, "%s", str.c_str() );
        else
            ImGui::Text( "%s", str.c_str() );
    }
}

} // namespace ImGuiHelpers

#ifdef __EMSCRIPTEN__
// JS -> C++ bridge for the mobile text form. Called from Module.ccall(...)
// inside UIUtils.cpp's EM_ASM overlay.
extern "C"
{
EMSCRIPTEN_KEEPALIVE
void emsMobileTextFormResult( int id, const char* text, int ok )
{
    if ( ok && text )
        ImGuiHelpers::MobileTextFormImpl::deliverResult( id, std::string( text ) );
    else
        ImGuiHelpers::MobileTextFormImpl::deliverResult( id, std::nullopt );
}
}
#endif
