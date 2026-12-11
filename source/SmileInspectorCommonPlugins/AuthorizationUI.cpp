#include "AuthorizationUI.h"

#include "SIUIElements.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"

#include "MRViewer/ImGuiHelpers.h"

#include "imgui_internal.h" // ImGui::GetActiveID

#include <cmath>
#include <optional>

namespace
{

// What the plaque is drawn of, measured before it is drawn
struct PlaqueRow
{
    std::string text;
    enum class Mark
    {
        None,
        Cross,
        Check
    } mark = Mark::None;
};

// Styles of the sign in screens, see SmileInspectorStyles.json
constexpr char cGroundStyle[] = "SignInGround";
constexpr char cCardStyle[] = "SignInCard";
constexpr char cTitleStyle[] = "SignInTitle";
constexpr char cNoteStyle[] = "SignInNote";
constexpr char cFooterStyle[] = "SignInFooter";
constexpr char cFieldStyle[] = "SignInField";
constexpr char cFieldActiveStyle[] = "SignInFieldActive";
constexpr char cFieldErrorStyle[] = "SignInFieldError";
constexpr char cMainButtonStyle[] = "SignInMainButton";
constexpr char cLinkStyle[] = "SignInLink";
constexpr char cPlaqueStyle[] = "SignInPlaque";

constexpr float cLogoHeight = 36.0f; // wide logo of 4.5:1 comes out 162 wide
constexpr float cFieldHeight = 40.0f;
constexpr float cButtonHeight = 44.0f;
constexpr float cPlaqueGap = 14.0f; // from the field the plaque stands beside
constexpr float cMarkSize = 12.0f; // the cross or the check of a plaque row

// The card lives between beginCard and endCard, so its style outlives the call that pushed it
std::optional<HelpersUI::WithStyle> sCardStyle;

float sScaled( const float value )
{
    return value * MR::UI::scale();
}

float sContentLeft()
{
    return ( ImGui::GetWindowWidth() - sScaled( SI::UI::Auth::cContentWidth ) ) * 0.5f;
}

ImVec2 sScreenSize()
{
    return { float( MR::getViewerInstance().framebufferSize.x ), float( MR::getViewerInstance().framebufferSize.y ) };
}

void sCross(
    ImDrawList& drawList, const ImVec2& center, const float halfSize, const ImU32 color, const float thickness )
{
    drawList.AddLine(
        { center.x - halfSize, center.y - halfSize }, { center.x + halfSize, center.y + halfSize }, color, thickness );
    drawList.AddLine(
        { center.x - halfSize, center.y + halfSize }, { center.x + halfSize, center.y - halfSize }, color, thickness );
}

void sCheckInCircle(
    ImDrawList& drawList, const ImVec2& center, const float radius, const ImU32 color, const float thickness )
{
    drawList.AddCircle( center, radius, color, 0, thickness );
    const ImVec2 points[] = {
        { center.x - radius * 0.45f, center.y + radius * 0.02f },
        { center.x - radius * 0.1f, center.y + radius * 0.35f },
        { center.x + radius * 0.45f, center.y - radius * 0.3f },
    };
    drawList.AddPolyline( points, 3, color, ImDrawFlags_None, thickness );
}

void sPlaque( const ImVec2& fieldMin, const ImVec2& fieldMax, const std::vector<PlaqueRow>& rows, const bool centred )
{
    if ( rows.empty() )
        return;

    const HelpersUI::WithStyle plaqueStyle( cPlaqueStyle );
    const ImVec2 padding = ImGui::GetStyle().FramePadding;
    const float markGap = ImGui::GetStyle().ItemSpacing.x;
    const float rowGap = ImGui::GetStyle().ItemSpacing.y;
    const float markSize = sScaled( cMarkSize );
    const float lineHeight = ImGui::GetFontSize();

    float textWidth = 0.f;
    bool anyMark = false;
    for ( const auto& row : rows )
    {
        textWidth = std::max( textWidth, ImGui::CalcTextSize( row.text.c_str() ).x );
        anyMark = anyMark || row.mark != PlaqueRow::Mark::None;
    }
    const float markColumn = anyMark ? markSize + markGap : 0.f;
    const ImVec2 size{
        padding.x * 2 + markColumn + textWidth,
        padding.y * 2 + rows.size() * lineHeight + ( rows.size() - 1 ) * rowGap };

    ImVec2 min{ fieldMax.x + sScaled( cPlaqueGap ), fieldMin.y };
    if ( centred )
        min.y = ( fieldMin.y + fieldMax.y - size.y ) * 0.5f;
    // the plaque may stand out of the card, but never out of the screen
    min.x = std::min( min.x, sScreenSize().x - size.x - sScaled( cPlaqueGap ) );
    const ImVec2 max{ min.x + size.x, min.y + size.y };

    auto& drawList = *ImGui::GetWindowDrawList();
    // the plaque stands out of the card, past the clip rectangle of its window
    drawList.PushClipRectFullScreen();
    drawList.AddRectFilled(
        min, max, SI::UI::styleColor( cPlaqueStyle, ImGuiCol_PopupBg ).getUInt32(),
        SI::UI::styleFloat( cPlaqueStyle, "FrameRounding" ) );

    const ImU32 text = SI::UI::styleColor( cPlaqueStyle, ImGuiCol_Text ).getUInt32();
    const float markThickness = sScaled( 1.5f );
    float y = min.y + padding.y;
    for ( const auto& row : rows )
    {
        float x = min.x + padding.x;
        const ImVec2 markCenter{ x + markSize * 0.5f, y + lineHeight * 0.5f };
        if ( row.mark == PlaqueRow::Mark::Cross )
            sCross( drawList, markCenter, markSize * 0.32f, text, markThickness );
        else if ( row.mark == PlaqueRow::Mark::Check )
            sCheckInCircle( drawList, markCenter, markSize * 0.5f, text, sScaled( 1.2f ) );
        // a heading is a row without a mark, and it starts where the marks do
        if ( row.mark != PlaqueRow::Mark::None )
            x += markColumn;
        drawList.AddText( { x, y }, text, row.text.c_str() );
        y += lineHeight + rowGap;
    }
    drawList.PopClipRect();
}

} // namespace

namespace SI::UI::Auth
{

void drawBackground()
{
    const HelpersUI::WithStyle groundStyle( cGroundStyle );
    MR::ImGuiMV::SetNextWindowPosMainViewport( ImVec2( 0, 0 ), ImGuiCond_Always );
    ImGui::SetNextWindowSize( sScreenSize(), ImGuiCond_Always );
    const auto windowFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNavFocus;

    ImGui::Begin( "Background", nullptr, windowFlags );
    ImGui::End();
}

bool beginCard( const char* id )
{
    const ImVec2 screen = sScreenSize();
    ImGui::SetNextWindowFocus();
    MR::ImGuiMV::SetNextWindowPosMainViewport(
        ImVec2( screen.x * 0.5f, screen.y * 0.5f ), ImGuiCond_Always, ImVec2( 0.5f, 0.5f ) );
    // a height of zero fits the card to what is drawn in it, every frame, so an error line grows it
    ImGui::SetNextWindowSize( ImVec2( sScaled( cCardWidth ), 0.f ), ImGuiCond_Always );

    sCardStyle.emplace( cCardStyle );

    if ( !ImGui::IsPopupOpen( id ) )
        ImGui::OpenPopup( id );

    const auto windowFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNavFocus;
    if ( ImGui::BeginPopup( id, windowFlags ) )
        return true;

    sCardStyle.reset();
    return false;
}

void endCard()
{
    ImGui::EndPopup();
    sCardStyle.reset();
}

void logo()
{
    ImGui::SetCursorPosX( sContentLeft() );
    SI::UI::wideLogoImage( sScaled( cLogoHeight ) );
}

void title( const std::string& text, const std::string& subtitle )
{
    {
        const HelpersUI::WithStyle titleStyle( cTitleStyle );
        const float width = ImGui::CalcTextSize( text.c_str() ).x;
        ImGui::SetCursorPosX( ( ImGui::GetWindowWidth() - width ) * 0.5f );
        ImGui::TextUnformatted( text.c_str() );
    }
    if ( subtitle.empty() )
        return;

    gap( 12.0f );
    note( subtitle );
}

void note( const std::string& text )
{
    const HelpersUI::WithStyle noteStyle( cNoteStyle );
    const float width = ImGui::CalcTextSize( text.c_str() ).x;
    ImGui::SetCursorPosX( ( ImGui::GetWindowWidth() - width ) * 0.5f );
    ImGui::TextUnformatted( text.c_str() );
}

ImGuiHelpers::TextFieldResult field(
    const char* id, const char* hint, std::string& value, const float width, FieldState state, bool* shown )
{
    const std::string label = std::string( "##" ) + id;
    // the input keeps the keyboard from one frame to the next, so its style can be chosen before it is drawn
    const bool active = ImGui::GetActiveID() == ImGui::GetID( label.c_str() );
    if ( state == FieldState::Normal && active )
        state = FieldState::Active;

    const HelpersUI::WithStyle fieldStyle( cFieldStyle );
    // Active and Error say only what they change, the rest of the field comes from the style above
    const HelpersUI::WithStyle stateStyle(
        state == FieldState::Active      ? cFieldActiveStyle
            : state == FieldState::Error ? cFieldErrorStyle
                                         : "" );

    return ImGuiHelpers::inputTextField( id, hint, value, { width, sScaled( cFieldHeight ) }, shown );
}

float contentLeft()
{
    return sContentLeft();
}

bool mainButton( const char* label )
{
    const HelpersUI::WithStyle buttonStyle( cMainButtonStyle );
    ImGui::SetCursorPosX( sContentLeft() );
    // unstyled button: Main type guard would cover style above with its own font and frame.
    // Enter submits from inside field as well: card is only thing on screen
    return ImGuiHelpers::button(
        label, { sScaled( cContentWidth ), sScaled( cButtonHeight ) }, nullptr, nullptr, ImGuiKey_Enter,
        /*considerPressedKey=*/true );
}

void footerText( const char* text )
{
    const HelpersUI::WithStyle footerStyle( cFooterStyle );
    ImGui::TextUnformatted( text );
}

float footerTextWidth( const char* text )
{
    const HelpersUI::WithStyle footerStyle( cFooterStyle );
    return ImGui::CalcTextSize( text ).x;
}

bool link( const char* label )
{
    const HelpersUI::WithStyle linkStyle( cLinkStyle );
    return ImGui::Link( label, styleColor( cLinkStyle, ImGuiCol_Text ).getUInt32() );
}

float linkWidth( const char* label )
{
    const HelpersUI::WithStyle linkStyle( cLinkStyle );
    return ImGui::CalcTextSize( label ).x;
}

void errorPlaque( const ImVec2& fieldMin, const ImVec2& fieldMax, const std::string& text )
{
    if ( text.empty() )
        return;
    sPlaque( fieldMin, fieldMax, { { text, PlaqueRow::Mark::Cross } }, true );
}

void requirementsPlaque(
    const ImVec2& fieldMin, const ImVec2& fieldMax, const std::string& heading, const std::vector<PlaqueLine>& lines )
{
    std::vector<PlaqueRow> rows;
    rows.reserve( lines.size() + 1 );
    rows.push_back( { heading, PlaqueRow::Mark::None } );
    for ( const auto& line : lines )
        rows.push_back( { line.text, line.met ? PlaqueRow::Mark::Check : PlaqueRow::Mark::Cross } );
    sPlaque( fieldMin, fieldMax, rows, false );
}

void gap( const float height )
{
    ImGui::Dummy( ImVec2( 0.f, sScaled( height ) ) );
}

} // namespace SI::UI::Auth
