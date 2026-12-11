#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIStyleGuards.h"
#include "UIStyleManager.h"
#include "UIUtils.h"

#include "MRViewer/MRColorTheme.h"

namespace
{

// The ribbon palette lives in MR::ColorTheme rather than in the styles json, so a Ribbon button pushes
// it by hand. The values repeat RibbonButtonDrawer::pushRibbonButtonColors for RootType::Toolbar, the
// one the side menus are drawn with. Any other type is left alone: its style already says all of this.
class RibbonPalette
{
public:
    RibbonPalette( const SI::UI::ButtonType type, const bool selected, const bool disabled )
    {
        if ( type != SI::UI::ButtonType::Ribbon )
            return;

        using RibbonColors = MR::ColorTheme::RibbonColorsType;
        const auto push = []( const ImGuiCol_ target, const RibbonColors color )
        {
            ImGui::PushStyleColor( target, MR::ColorTheme::getRibbonColor( color ).getUInt32() );
        };

        if ( selected )
        {
            push( ImGuiCol_Button, RibbonColors::RibbonButtonActive );
            push( ImGuiCol_ButtonHovered, RibbonColors::RibbonButtonActiveHovered );
            push( ImGuiCol_ButtonActive, RibbonColors::RibbonButtonActiveClicked );
            push( ImGuiCol_Text, RibbonColors::TextEnabled );
        }
        else
        {
            // In the ribbon such a button is transparent at rest and takes the strip behind it; here
            // there may be the scene behind it instead, so it carries the ground of the ribbon itself.
            push( ImGuiCol_Button, RibbonColors::Background );
            push( ImGuiCol_ButtonHovered, RibbonColors::ToolbarHovered );
            push( ImGuiCol_ButtonActive, RibbonColors::ToolbarClicked );
            push( ImGuiCol_Text, disabled ? RibbonColors::TextDisabled : RibbonColors::Text );
        }
        pushed_ = 4;
    }
    ~RibbonPalette()
    {
        if ( pushed_ > 0 )
            ImGui::PopStyleColor( pushed_ );
    }
    // The ribbon tints its icons with the text colour, which is how a selected button gets a white icon
    // on its filled background. Read after the push, so it follows the state.
    std::optional<MR::Color> iconColor() const
    {
        if ( pushed_ == 0 )
            return {};
        const ImVec4 text = ImGui::ColorConvertU32ToFloat4( ImGui::GetColorU32( ImGuiCol_Text ) );
        return MR::Color( text.x, text.y, text.z, text.w );
    }
private:
    int pushed_ = 0;
};

// A style that paints the disabled state itself has said everything, so ImGui is told not to fade it on
// top of that: the pale fill would let the scene through where the button is meant to be a solid plate.
class FinalWhenDisabled
{
public:
    FinalWhenDisabled( const bool paintsDisabled ) : paintsDisabled_( paintsDisabled )
    {
        if ( paintsDisabled_ )
            ImGui::PushStyleVar( ImGuiStyleVar_DisabledAlpha, 1.f );
    }
    ~FinalWhenDisabled()
    {
        if ( paintsDisabled_ )
            ImGui::PopStyleVar();
    }
private:
    const bool paintsDisabled_ = false;
};

// Everything a button of this type wears while it is in this state: the style of the state, and over it
// the theme palette of a Ribbon button, which is in no style. Holding them in one object keeps them
// pushed for exactly as long as the button is being drawn, and popped in the order they went on.
class ButtonLook
{
public:
    ButtonLook( const SI::UI::ButtonType type, const char* idLabel, const bool selected, const char* disableReason );

    // The style may paint the icon apart from the caption; without it the button decides for itself
    std::optional<MR::Color> iconColor() const
    {
        if ( const auto color = ribbon_.iconColor() )
            return color;
        const auto style = style_.style();
        return style ? style->tryGetIconColor() : std::nullopt;
    }
private:
    const bool disabled_ = false;
    const std::string styleName_;
    HelpersUI::WithStyle style_;
    RibbonPalette ribbon_;
    FinalWhenDisabled finalWhenDisabled_;
};

// The name a type wears in the styles json, without the suffix that says the state. The three "Active"
// types of the older vocabulary are a type and a state written as one word, and come apart here.
std::string sTypeName( SI::UI::ButtonType type )
{
    switch ( type )
    {
    case SI::UI::ButtonType::MainActive:
        [[fallthrough]];
    case SI::UI::ButtonType::Main:
        return "Main";
    case SI::UI::ButtonType::Secondary:
        return "Secondary";
    case SI::UI::ButtonType::Tertiary:
        return "Tertiary";
    case SI::UI::ButtonType::Destructive:
        return "Destructive";
    case SI::UI::ButtonType::Option:
        return "Option";
    case SI::UI::ButtonType::Ribbon:
        return "Ribbon";
    case SI::UI::ButtonType::CancelActive:
        [[fallthrough]];
    case SI::UI::ButtonType::Cancel:
        return "Cancel";
    case SI::UI::ButtonType::Previous:
        return "Previous";
    case SI::UI::ButtonType::AcceptGoNext:
        return "AcceptGoNext";
    case SI::UI::ButtonType::StandardActive:
        [[fallthrough]];
    case SI::UI::ButtonType::Standard:
        [[fallthrough]];
    default:
        return "Standard";
    }
}

// A type that says "selected" in its own name, from before a state was a thing of its own
bool sTypeIsSelected( SI::UI::ButtonType type )
{
    return type == SI::UI::ButtonType::MainActive || type == SI::UI::ButtonType::CancelActive ||
        type == SI::UI::ButtonType::StandardActive;
}

// Button over scene takes same style name prefixed with "Viewer". Only viewers look for it:
// account that brands its viewer would otherwise repaint dialogs of application too
std::string sViewerStyleName( const std::string& name )
{
#ifdef VIEWER_ONLY
    return "Viewer" + name;
#else
    (void)name;
    return {};
#endif
}

// hasStyle and not getStyle: missing style is normal here, not mistake to log
bool sStyleDeclared( const std::string& name )
{
    auto& styles = HelpersUI::StyleManager::instance();
    const std::string overriding = sViewerStyleName( name );
    return ( !overriding.empty() && styles.hasStyle( overriding ) ) || styles.hasStyle( name );
}

std::string sStyleOf( const std::string& name )
{
    const std::string overriding = sViewerStyleName( name );
    return !overriding.empty() && HelpersUI::StyleManager::instance().hasStyle( overriding ) ? overriding : name;
}

// Style names state would like, most particular first; state with none takes plain one
std::vector<std::string> sWantedButtonStyles( const std::string& typeName, const SI::UI::ButtonState state )
{
    switch ( state )
    {
    case SI::UI::ButtonState::Hovered:
        return { typeName + "HoveredButton" };
    case SI::UI::ButtonState::Pressed:
        return { typeName + "PressedButton" };
    case SI::UI::ButtonState::PressedHovered:
        return { typeName + "PressedHoveredButton", typeName + "PressedButton", typeName + "ActiveButton" };
    case SI::UI::ButtonState::Selected:
        return { typeName + "ActiveButton", typeName + "PressedButton" };
    case SI::UI::ButtonState::Disabled:
        return { typeName + "DisabledButton" };
    default:
        return {};
    }
}

bool sIsDisabled( const char* label, const char* disableReason )
{
    return ( disableReason && *disableReason != '\0' ) || !ImGuiHelpers::checkPermission( label );
}

// The name ImGui knows the button by, which is not quite the label it was given: the permission part is
// stripped off before the button is drawn, and an iconic one draws its caption itself and hides the
// label behind a "##". Ask under any other name and the button is never hovered nor pressed.
std::string sButtonId( const char* buttonLabel, const bool iconic )
{
    const std::string label = ImGuiHelpers::getLabelWithRemovedPermissionPart( buttonLabel );
    return iconic ? "##" + label : label;
}

// Out of the class: reads sIsDisabled, which is declared below the classes
ButtonLook::ButtonLook(
    const SI::UI::ButtonType type, const char* idLabel, const bool selected, const char* disableReason )
  : disabled_( sIsDisabled( idLabel, disableReason ) ),
    styleName_( SI::UI::getStyleButton( type, SI::UI::buttonState( idLabel, selected, disabled_ ) ) ),
    style_( styleName_ ), ribbon_( type, selected, disabled_ ),
    finalWhenDisabled_( disabled_ && styleName_.ends_with( "DisabledButton" ) )
{}

#define PLUGIN_DIALOG_BUTTON_STYLE_GUARD( type, buttonLabel, selected, disableReason ) \
    const ButtonLook buttonLook( \
        ( type ), sButtonId( ( buttonLabel ), false ).c_str(), ( selected ), ( disableReason ) );

#define PLUGIN_DIALOG_ICONIC_BUTTON_STYLE_GUARD( type, buttonLabel, selected, disableReason ) \
    const ButtonLook buttonLook( \
        ( type ), sButtonId( ( buttonLabel ), true ).c_str(), ( selected ), ( disableReason ) );

} // anonymous namespace

namespace SI::UI
{

bool button(
    const ButtonType type, const char* buttonLabel, const MR::Vector2f& buttonSize, const char* tooltip /*= nullptr*/,
    const char* disableReason /*= nullptr*/, const ImGuiKey key /*= ImGuiKey_None*/,
    const bool considerPressedKey /*= false*/ )
{
    PLUGIN_DIALOG_BUTTON_STYLE_GUARD( type, buttonLabel, false, disableReason );
    return ImGuiHelpers::button( buttonLabel, buttonSize, tooltip, disableReason, key, considerPressedKey );
}

float buttonWidth( const ButtonType type, const std::string& buttonLabel, const std::optional<MR::Vector2f>& iconSize )
{
    // every state of a type keeps the font and the padding of its default one; the caption on one line, up to "##"
    const HelpersUI::WithStyle look( getStyleButton( type ) );
    const char* label = buttonLabel.c_str();
    return ImGuiHelpers::buttonCaptionWidth(
        { std::string( label, ImGui::FindRenderedTextEnd( label ) ) }, iconSize ? iconSize->x : 0.f );
}

float buttonWidth(
    const ButtonType type, const std::vector<std::string>& buttonLabels, const std::optional<MR::Vector2f>& iconSize )
{
    const HelpersUI::WithStyle look( getStyleButton( type ) );
    std::vector<std::string> captions;
    for ( const auto& buttonLabel : buttonLabels )
        captions.emplace_back( buttonLabel.c_str(), ImGui::FindRenderedTextEnd( buttonLabel.c_str() ) );
    return ImGuiHelpers::buttonCaptionWidth( captions, iconSize ? iconSize->x : 0.f );
}

float buttonWidthToFit(
    const ButtonType type, const std::string& buttonLabel, const float buttonWidth,
    const std::optional<MR::Vector2f>& iconSize )
{
    const HelpersUI::WithStyle look( getStyleButton( type ) );
    const float iconWidth = iconSize ? iconSize->x : 0.f;
    const auto lines = ImGuiHelpers::buttonCaptionLines( buttonLabel, buttonWidth, iconWidth );
    return std::max( buttonWidth, ImGuiHelpers::buttonCaptionWidth( lines, iconWidth ) );
}

bool buttonUnique(
    const ButtonType type, const char* buttonLabel, const MR::Vector2f& buttonSize, int& value, int ownValue,
    const char* tooltip /*= nullptr*/, const char* disableReason /*= nullptr*/, const ImGuiKey key /*= ImGuiKey_None*/,
    const bool considerPressedKey /*= false*/ )
{
    const bool active = ( value == ownValue ); // was pressed
    PLUGIN_DIALOG_BUTTON_STYLE_GUARD( type, buttonLabel, active, disableReason );
    return ImGuiHelpers::buttonUnique(
        buttonLabel, buttonSize, value, ownValue, tooltip, disableReason, key, considerPressedKey );
}

MR::Vector2f buttonIconSize()
{
    const float side = scaleScreenPoint( cButtonIconSizeUnscaled );
    return { side, side };
}

bool buttonIconicSvg(
    const ButtonType type, const std::string& iconLabel, const MR::Vector2f& iconSize, const char* buttonLabel,
    const MR::Vector2f& buttonSize, const char* tooltip, const char* disableReason, ImGuiHelpers::IconVAlign iconVAlign,
    const ImGuiKey key, const bool considerPressedKey, const bool selected )
{
    return buttonIconicSvg(
        type, iconLabel, iconSize, buttonLabel, buttonSize,
        ButtonIconicSvgParams{
            .tooltip = tooltip,
            .disableReason = disableReason,
            .iconVAlign = iconVAlign,
            .key = key,
            .considerPressedKey = considerPressedKey,
            .selected = selected } );
}

bool buttonIconicSvg(
    const ButtonType type, const std::string& iconLabel, const MR::Vector2f& iconSize, const char* buttonLabel,
    const MR::Vector2f& buttonSize, const ButtonIconicSvgParams& params )
{
    PLUGIN_DIALOG_ICONIC_BUTTON_STYLE_GUARD( type, buttonLabel, params.selected, params.disableReason );
    return ImGuiHelpers::buttonIconicSvg(
        iconLabel, iconSize, buttonLabel, buttonSize,
        ImGuiHelpers::ButtonIconicSvgParams{
            .tooltip = params.tooltip,
            .disableReason = params.disableReason,
            .iconVAlign = params.iconVAlign,
            .key = params.key,
            .considerPressedKey = params.considerPressedKey,
            .iconColor = buttonLook.iconColor(),
            .logPress = params.logPress } );
}

bool buttonIconicUniqueSvg(
    const ButtonType type, const std::string& iconLabel, const MR::Vector2f& iconSize, const char* buttonLabel,
    const MR::Vector2f& buttonSize, int& value, const int ownValue, const char* tooltip /*= nullptr*/,
    const char* disableReason /*= nullptr*/, const ImGuiHelpers::IconVAlign iconVAlign /*= Center*/,
    const ImGuiKey key /*= ImGuiKey_None*/, const bool considerPressedKey /*= false*/ )
{
    if ( !buttonIconicSvg(
             type, iconLabel, iconSize, buttonLabel, buttonSize, tooltip, disableReason, iconVAlign, key,
             considerPressedKey, value == ownValue ) )
        return false;
    value = ownValue;
    return true;
}

bool pushButton(
    const ButtonType type, const char* buttonLabel, const MR::Vector2f& buttonSize, bool& pushed,
    const char* tooltip /*= nullptr*/, const char* disableReason /*= nullptr*/, const ImGuiKey key /*= ImGuiKey_None*/,
    const bool considerPressedKey /*= false*/ )
{
    PLUGIN_DIALOG_BUTTON_STYLE_GUARD( type, buttonLabel, pushed, disableReason );
    return ImGuiHelpers::pushButton( buttonLabel, buttonSize, pushed, tooltip, disableReason, key, considerPressedKey );
}

bool pushButtonIconicSvg(
    const ButtonType type, const std::string& iconLabel, const MR::Vector2f& iconSize, const char* buttonLabel,
    const MR::Vector2f& buttonSize, bool& pushed, const char* tooltip /*= nullptr*/,
    const char* disableReason /*= nullptr*/, const ImGuiKey key /*= ImGuiKey_None*/,
    const bool considerPressedKey /*= false*/ )
{
    if ( !buttonIconicSvg(
             type, iconLabel, iconSize, buttonLabel, buttonSize,
             ButtonIconicSvgParams{
                 .tooltip = tooltip,
                 .disableReason = disableReason,
                 .key = key,
                 .considerPressedKey = considerPressedKey,
                 .selected = pushed,
                 .logPress = false } ) )
        return false;
    pushed = !pushed;
    // the one line of the press, with the state it left, as the push buttons of ImGuiHelpers write it
    Logs::info( "Button (pushButtonIconicSvg) `{}` pressed, new pushed value: {}", buttonLabel, pushed );
    return true;
}

ButtonState buttonState( const char* buttonLabel, const bool selected, const bool disabled )
{
    if ( disabled )
        return ButtonState::Disabled;

    const bool held = MR::UI::isItemActive( buttonLabel );
    const bool hovered = ImGui::GetHoveredID() == ImGui::GetID( buttonLabel );
    if ( held )
        return hovered ? ButtonState::PressedHovered : ButtonState::Pressed;
    // Selected before hovered: a button that is on says so first, and the hovered look of a role is the
    // answer to the mouse rather than a state to be in
    if ( selected )
        return ButtonState::Selected;
    return hovered ? ButtonState::Hovered : ButtonState::Default;
}

std::string getStyleButton( const ButtonType type, const ButtonState state )
{
    const std::string typeName = sTypeName( type );
    // A type that says "selected" in its own name is that type in that state, unless the mouse says more
    const ButtonState actual = sTypeIsSelected( type ) && state == ButtonState::Default ? ButtonState::Selected : state;

    // First name json declares wins; plain style closes chain, which keeps type with no look
    // of its own per state drawn exactly as before
    for ( const std::string& name : sWantedButtonStyles( typeName, actual ) )
        if ( sStyleDeclared( name ) )
            return sStyleOf( name );

    const std::string plain = typeName + "Button";
    // A Ribbon button as a rule wears no style at all: its palette is the theme's, which the styles json
    // knows nothing about. It says one only where the theme has nothing to say - the outline, the
    // rounding - and an account that draws it without an outline simply declares that style empty.
    if ( type == ButtonType::Ribbon && !sStyleDeclared( plain ) )
        return {};

    return sStyleOf( plain );
}

} // namespace SI::UI
