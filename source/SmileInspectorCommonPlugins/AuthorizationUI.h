#pragma once

// Pieces both sign in screens are drawn of: native form and one button of browser authorization alike

#include "UIUtils.h"

#include <imgui.h>

#include <string>
#include <vector>

namespace SI::UI::Auth
{

// The width of the card and of what is laid out across it, unscaled
inline constexpr float cCardWidth = 520.0f;
inline constexpr float cContentWidth = 408.0f;

// What a field says about its value: nothing, that it is being typed into, or that it is wrong
enum class FieldState
{
    Normal,
    Active,
    Error
};

// A line of a plaque: the text and whether it holds, which draws a check in a circle for it rather than a cross
struct PlaqueLine
{
    std::string text;
    bool met = false;
};

// The light ground under the whole screen, drawn as a window of its own behind the card
void drawBackground();

// Pushes the colours and the style of the card and opens it as a popup centred on the screen, as wide as
// cCardWidth and as tall as what is drawn in it. endCard() is to be called only when this returns true.
bool beginCard( const char* id );
void endCard();

// Where the content of the card starts, as a cursor position in it
float contentLeft();

// The wide logo of the account at the left of the content, the mark alone when there is no wide one
void logo();

// The title of the card, centred, and a muted line under it when one is given
void title( const std::string& text, const std::string& subtitle = {} );

// A muted line, centred: what a form asks for, under its title
void note( const std::string& text );

// A field of the card, as wide as width (scaled): ImGuiHelpers draws it, the state picks its style.
// Active is taken from the focus when Normal is passed. The rectangle comes back for the plaque that
// stands beside it
ImGuiHelpers::TextFieldResult field(
    const char* id, const char* hint, std::string& value, const float width, FieldState state = FieldState::Normal,
    bool* shown = nullptr );

// The main button of the card, across the content; Enter presses it too
bool mainButton( const char* label );

// The text and the green link of the footer
void footerText( const char* text );
bool link( const char* label );
// How wide footer text and link are, for a row aligned to the right of the content
float footerTextWidth( const char* text );
float linkWidth( const char* label );

// A dark plaque to the right of [fieldMin, fieldMax]: one line with a cross for an error, or a heading and
// lines with a cross or a check for the requirements of a password. It may stand out of the card.
void errorPlaque( const ImVec2& fieldMin, const ImVec2& fieldMax, const std::string& text );
void requirementsPlaque(
    const ImVec2& fieldMin, const ImVec2& fieldMax, const std::string& heading, const std::vector<PlaqueLine>& lines );

// Vertical gap, unscaled
void gap( const float height );

} // namespace SI::UI::Auth
