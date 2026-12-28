#pragma once
#include "exports.h"

#include "ActiveJaw.h"
#include "UIUtils.h" // for ImGuiHelpers::IconVAlign, used as a default argument below

#include "SmileInspectorBasicUtils/AppTheme.h" // for AppTheme::cLogoIcon

#include <magic_enum/magic_enum.hpp>

namespace MR
{
struct MenuItemInfo;
} // namespace MR

namespace SI::UI
{

// The track height of a segmented switcher, unscaled: every switcher of a dialog is drawn at it unless the design
// gives one its own
COREPLUGINS_API float getSegmentedSwitcherHeightUnscaled();

// Dialog tab height, unscaled: 6 of padding, a line of text of 16 and 6 again; the line under the bar
// stands below that. ImGui has no such setting, so the tabs work padding out from font, as combo() does
inline constexpr float cDialogTabsHeightUnscaled = 28.f;
// and the least a tab may keep beside its caption, where the design's own padding does not fit
inline constexpr float cDialogTabsMinPaddingXUnscaled = 2.f;

// Icon of hint and frame of its key, unscaled, per design
inline constexpr float cHintIconHeightUnscaled = 16.f;
inline constexpr MR::Vector2f cHintKeySizeUnscaled{ 29.f, 18.f };

// The icon on a button, unscaled, per design
inline constexpr float cButtonIconSizeUnscaled = 16.f;

// The mark on a note plate, unscaled, per design
inline constexpr float cNotePlateIconHeightUnscaled = 14.f;

// The svg icon of a button at the size the design draws it, already scaled: buttonIconicSvg rasterizes the svg at the
// size it is handed
COREPLUGINS_API MR::Vector2f buttonIconSize();

// Combo box height, unscaled; combo() works padding out from font, as slider() does
inline constexpr float cComboHeight = 24.f;

// The caption beside an element - quieter and smaller than what the element itself says. Its colour is
// the LabelColor of the element's style; an element whose caption ImGui draws has to draw it itself
inline constexpr float cLabelFontSize = 10.f;

// Slider height, unscaled. ImGui has no such setting, so slider() works padding out from font;
// pass nullopt to leave height to ImGui
inline constexpr float cSliderHeight = 24.f;

// Slider look, applied by slider() itself: grab is SliderColor and SliderActiveColor, track BackgroundColor
inline constexpr char cSliderStyle[] = "Slider";
inline constexpr char cInputTextStyle[] = "InputText";
// field showing value it does not take: InputText on grey ground, text quieter
inline constexpr char cInputTextReadOnlyStyle[] = "InputTextReadOnly";
inline constexpr char cSliderHoveredStyle[] = "SliderHovered";
inline constexpr char cSliderDisabledStyle[] = "SliderDisabled";
// drag() under the mouse and while it is dragged or typed into: a field has no grab to light, so its frame takes the
// brand
inline constexpr char cDragHoveredStyle[] = "DragHovered";
// Look of ticked box, applied by checkbox() and radioButton(): fill, outline, hover tint and mark.
// Caller names own style only for what differs - spacing to caption, font
inline constexpr char cCheckboxStyle[] = "Checkbox";
inline constexpr char cCheckboxCheckedStyle[] = "CheckboxChecked";
inline constexpr char cCheckboxDisabledStyle[] = "CheckboxDisabled";
inline constexpr char cCheckboxCheckedDisabledStyle[] = "CheckboxCheckedDisabled";
inline constexpr char cCheckboxGrayCaptionStyle[] = "CheckboxGrayCaption";
// ticked radio button differs: colour is on dot, not on circle around it
inline constexpr char cRadioButtonCheckedStyle[] = "RadioButtonChecked";
inline constexpr char cRadioButtonCheckedDisabledStyle[] = "RadioButtonCheckedDisabled";
// Every separator of ours: line colour and font of text on it, plus one sectionHeader needs
// for title written under line instead of on it
inline constexpr char cSeparatorStyle[] = "Separator";
inline constexpr char cHintTextStyle[] = "HintText";
// Tabs of a dialog: no plate under a tab, a line under the whole bar and a green one under the selected
inline constexpr char cDialogTabsStyle[] = "DialogTabs";
// A table a dialog stands its actions in, two to a row: what it carries is the room between them
inline constexpr char cDialogActionsGridStyle[] = "DialogActionsGrid";
// and the same grid of one row, which keeps no room above or below itself
inline constexpr char cDialogActionsRowStyle[] = "DialogActionsRow";
// A note under a control: the blue plate of the design, drawn by note()
inline constexpr char cDialogNoteStyle[] = "DialogNote";
// A note of a panel: the grey plate with a mark, drawn by notePlate()
inline constexpr char cPanelNoteStyle[] = "PanelNote";
// and the style the count inside that plate is written in
inline constexpr char cPanelNoteAccentStyle[] = "PanelNoteAccent";
// Tab that hides and shows a panel, see panelToggleTab
inline constexpr char cPanelToggleTabStyle[] = "PanelToggleTab";
// Dialog header: plate behind caption and its font; beginCustomStatePlugin pushes it
inline constexpr char cDialogHeaderStyle[] = "DialogHeaderBaseStyle";
// and a toggle of it that is on, as the short-form button while the dialog is shown in full
inline constexpr char cDialogHeaderToggleOnStyle[] = "DialogHeaderToggleOn";
// Line telling what a request did not bring - comments, files of case: regular font, in colour of error
inline constexpr char cErrorLineStyle[] = "CommentsWidgetError";
// Setups menu: its colours are read, not pushed - table row background takes no style
inline constexpr char cSetupsMenuStyle[] = "SetupsMenu";
// Caption of the main setup, wherever setups are listed; goes over the style of the element drawing it
inline constexpr char cMainSetupRowStyle[] = "MainSetupRow";
// Dialog outline, painted by hand where dialog draws its own window; read, not pushed
inline constexpr char cDialogBaseStyle[] = "DialogBaseStyle";
// The scrollbar of what a dialog scrolls; pushed around the Begin that draws the bar
inline constexpr char cDialogScrollbarStyle[] = "DialogScrollbar";
// Same dialog without outline, for one that draws its own ground - chromeless popup
inline constexpr char cDialogWindowNoOutlineStyle[] = "DialogWindowNoOutline";
// Setups dialog: menu rather than form, so padding and rounding of its own
inline constexpr char cRevisionsDialogStyle[] = "RevisionsDialog";
// and same table dressed as form, with more room around its rows
inline constexpr char cExportToViewerDialogStyle[] = "ExportToViewerDialog";
// Hints panel at foot of dialog: ground, outline, caption font and smaller hint font
inline constexpr char cInfoFrameStyle[] = "InfoFrame";
inline constexpr char cInfoFrameHintStyle[] = "InfoFrameHint";
// and field for a value, on ground of its own
inline constexpr char cInfoFrameValueStyle[] = "InfoFrameValue";
// and frame for key of hint
inline constexpr char cInfoFrameKeyStyle[] = "InfoFrameKey";
// and same panel shown as tooltip
inline constexpr char cInfoFrameTooltipStyle[] = "InfoFrameTooltip";
// What dialog says rather than asks: line by its picture and hints below it
inline constexpr char cDialogInstructionStyle[] = "DialogInstruction";
// Plate dialog table stands on, under its buttons and headers
inline constexpr char cDialogTableStyle[] = "DialogTable";
// The selected row of such a table and the one under the mouse
inline constexpr char cDialogTableRowStyle[] = "DialogTableRow";
// The checks button of a row of the placed attachments, its icon coloured by how many checks the attachment takes:
// all of them, some switched off, none
inline constexpr char cAttachmentChecksButtonStyle[] = "AttachmentChecksButton";
inline constexpr char cAttachmentChecksButtonSomeOffStyle[] = "AttachmentChecksButtonSomeOff";
inline constexpr char cAttachmentChecksButtonNoChecksStyle[] = "AttachmentChecksButtonNoChecks";
// A table of stages, a row a stage and its number left of it: the staging table and the export table
inline constexpr char cStageTableStyle[] = "StageTable";
// The captions of the columns of such a table, bold
inline constexpr char cStageTableHeaderStyle[] = "StageTableHeader";
// Drop zone of scan: ground and tint under dragged file; drawn by hand, so colour is read
inline constexpr char cDropAreaStyle[] = "DropArea";

// Svg files of design, named here so rename fails to compile instead of drawing nothing. Kept in alphabetical order
inline constexpr char cAiStarsIcon[] = "ai_stars.svg";
// a setup approved; its pair is cRejectedIcon
inline constexpr char cApprovedIcon[] = "setup_approve.svg";
inline constexpr char cAttachIcon[] = "attach.svg";
// the checks of an attachment; its pair, with a slash over it, is cAttachmentChecksOffIcon
inline constexpr char cAttachmentChecksIcon[] = "attachment_checks.svg";
inline constexpr char cAttachmentChecksOffIcon[] = "attachment_checks_off.svg";
inline constexpr char cCameraIcon[] = "camera.svg";
inline constexpr char cChevronDownIcon[] = "chevron_down.svg";
inline constexpr char cChevronLeftIcon[] = "chevron_left.svg";
inline constexpr char cChevronRightIcon[] = "chevron_right.svg";
inline constexpr char cChevronUpIcon[] = "chevron_up.svg";
// a copy of a setup or of an attachment
inline constexpr char cCopyIcon[] = "copy.svg";
// the cross that deletes what it stands on; HelpersUI::getCrossTexture rasterizes it
inline constexpr char cDeleteContourIcon[] = "delete_contour.svg";
inline constexpr char cDeleteIcon[] = "delete.svg";
inline constexpr char cDownArrowIcon[] = "down_arrow.svg";
inline constexpr char cFineTuneIcon[] = "fine_tune.svg";
// the question in a circle: the Help button of the header, white as the file is, and the mark beside the name of a
// dialog, repainted in the colour of its style
inline constexpr char cHelpIcon[] = "help_question.svg";
inline constexpr char cInfoIcon[] = "info.svg";
inline constexpr char cLeftArrowIcon[] = "left_arrow.svg";
inline constexpr char cMouseLeftIcon[] = "mouse_left.svg";
// a setup rejected; its pair is cApprovedIcon
inline constexpr char cRejectedIcon[] = "setup_reject.svg";
// renaming a setup, and editing a comment the same way
inline constexpr char cRenameIcon[] = "rename.svg";
inline constexpr char cRequiredMarkIcon[] = "required_mark.svg";
inline constexpr char cRightArrowIcon[] = "right_arrow.svg";
inline constexpr char cRightViewIcon[] = "right_view.svg";
inline constexpr char cRotateArrowIcon[] = "rotate_arrow.svg";
inline constexpr char cSupplementaryFilesIcon[] = "supplementary_files.svg";
inline constexpr char cUpArrowIcon[] = "up_arrow.svg";
inline constexpr char cWarningIcon[] = "warning.svg";

// What button is for. First group - roles of design: role is one button wherever it is drawn, and
// styles json tells grounds apart by "Viewer" prefix. Second group - older dialog vocabulary, same
// thing in other words, goes away as callers move to roles.
enum class ButtonType
{
    Main, // the primary action
    Secondary,
    Tertiary,
    Destructive,
    Option, // an item of a list of choices
    Ribbon, // looks like a ribbon item: its palette comes from MR::ColorTheme, not from the styles json

    Standard, // normal button
    StandardActive, // normal button selected (active push or unique button)
    MainActive, // highlighted primary action (active push or unique button)
    Cancel, // secondary or destructive reset/restore action
    CancelActive, // secondary or destructive reset/restore action (active push or unique button)

    // Probably such types should not have active state ( and Cancel probably)
    Previous, // Go to previous step action
    AcceptGoNext, // Go to next step action (assuming acceptance)
    // Next // Go to next step action ( no acceptance assumed, just for going there and back)
};

// What the mouse is doing to a button. Selected is not a state of the mouse but of the application - a
// push button that is on, the chosen item of a list - and it outranks the rest while nothing is pressed.
enum class ButtonState
{
    Default,
    Hovered,
    Pressed,
    PressedHovered,
    Selected,
    Disabled,
};

// Lifecycle of a "fetch on first interaction" asynchronous load.
// Transitions: NotLoaded -> Loading (caller, inside the trigger callback) ->
// Loaded (caller, from the response; sets `error` on failure).
enum class AsyncLoadState
{
    NotLoaded,
    Loading,
    Loaded,
};

struct AsyncLoad
{
    AsyncLoadState state = AsyncLoadState::NotLoaded;
    std::string error; // shown below the content; empty on success
};

// RAII wrapper around collapsingHeader that draws a thin vertical bar on the left of the expanded body,
// visually grouping the body contents with their section header.
//
// Usage:
//   if ( auto section = SI::UI::CollapsingBlock( "Label" ) )
//   {
//       // body: drawn indented by a few pixels, with a vertical bar to the left
//   }
//
// Must be assigned to a named variable so the destructor fires after the body. Not copyable/movable.
class COREPLUGINS_API CollapsingBlock
{
public:
    explicit CollapsingBlock( const char* label, ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_None );
    ~CollapsingBlock();

    CollapsingBlock( const CollapsingBlock& ) = delete;
    CollapsingBlock& operator=( const CollapsingBlock& ) = delete;
    CollapsingBlock( CollapsingBlock&& ) = delete;
    CollapsingBlock& operator=( CollapsingBlock&& ) = delete;

    explicit operator bool() const noexcept { return open_; }
private:
    bool open_ = false;
    float indentPx_ = 0.f;
    float barScreenX_ = 0.f;
    float barStartScreenY_ = 0.f;
};

// A width of 0 in buttonSize fits the button to its caption under the look of its type
COREPLUGINS_API bool button(
    const ButtonType type, const char* buttonLabel, const MR::Vector2f& buttonSize, const char* tooltip = nullptr,
    const char* disableReason = nullptr, const ImGuiKey key = ImGuiKey_None, const bool considerPressedKey = false );

// The same width (scaled px), known before the button is drawn - for a layout that needs it first, such as a
// right-aligned button. The caption is measured up to "##", in the font and padding of the type; @p iconSize
// (scaled px) is the icon a buttonIconicSvg puts beside it
COREPLUGINS_API float buttonWidth(
    const ButtonType type, const std::string& buttonLabel, const std::optional<MR::Vector2f>& iconSize = {} );
// The widest of these captions: a button whose caption changes, such as Add / Remove, keeps one width with any of them
COREPLUGINS_API float buttonWidth(
    const ButtonType type, const std::vector<std::string>& buttonLabels,
    const std::optional<MR::Vector2f>& iconSize = {} );

// The width (scaled px) a button of @p type keeps when it is meant to be @p buttonWidth wide: its caption broken into
// lines for that width, as button() breaks it, and the button made wider only when a line - a single long word - is
// still wider than that. @p iconSize is an icon beside the caption, as buttonIconicSvg draws it
COREPLUGINS_API float buttonWidthToFit(
    const ButtonType type, const std::string& buttonLabel, const float buttonWidth,
    const std::optional<MR::Vector2f>& iconSize = {} );
COREPLUGINS_API bool buttonUnique(
    const ButtonType type, const char* buttonLabel, const MR::Vector2f& buttonSize, int& value, int ownValue,
    const char* tooltip = nullptr, const char* disableReason = nullptr, const ImGuiKey key = ImGuiKey_None,
    const bool considerPressedKey = false );

// What a styled buttonIconicSvg is told beyond its look, its icon, its caption and its size, each field named at the
// call
struct ButtonIconicSvgParams
{
    const char* tooltip = nullptr;
    const char* disableReason = nullptr;
    ImGuiHelpers::IconVAlign iconVAlign = ImGuiHelpers::IconVAlign::Center;
    ImGuiKey key = ImGuiKey_None;
    bool considerPressedKey = false;
    // a button that is on - a plugin already open, the chosen item
    bool selected = false;
    // off where the caller writes the press itself, with what it changed - a push button its new state
    bool logPress = true;
};

// ImGuiHelpers::buttonIconicSvg under the button style of `type`, which paints the icon as well when it says an
// IconColor
COREPLUGINS_API bool buttonIconicSvg(
    const ButtonType type, const std::string& iconLabel, const MR::Vector2f& iconSize, const char* buttonLabel,
    const MR::Vector2f& buttonSize, const ButtonIconicSvgParams& params );
// The same with the parameters in a row, forwarded to the one above
COREPLUGINS_API bool buttonIconicSvg(
    const ButtonType type, const std::string& iconLabel, const MR::Vector2f& iconSize, const char* buttonLabel,
    const MR::Vector2f& buttonSize, const char* tooltip = nullptr, const char* disableReason = nullptr,
    ImGuiHelpers::IconVAlign iconVAlign = ImGuiHelpers::IconVAlign::Center, const ImGuiKey key = ImGuiKey_None,
    const bool considerPressedKey = false, const bool selected = false );

// One of a group of which one is on, with an svg: lit while @p value is @p ownValue, and a press sets it so
COREPLUGINS_API bool buttonIconicUniqueSvg(
    const ButtonType type, const std::string& iconLabel, const MR::Vector2f& iconSize, const char* buttonLabel,
    const MR::Vector2f& buttonSize, int& value, const int ownValue, const char* tooltip = nullptr,
    const char* disableReason = nullptr, const ImGuiHelpers::IconVAlign iconVAlign = ImGuiHelpers::IconVAlign::Center,
    const ImGuiKey key = ImGuiKey_None, const bool considerPressedKey = false );

COREPLUGINS_API bool pushButton(
    const ButtonType type, const char* buttonLabel, const MR::Vector2f& buttonSize, bool& pushed,
    const char* tooltip = nullptr, const char* disableReason = nullptr, const ImGuiKey key = ImGuiKey_None,
    const bool considerPressedKey = false );

// One that stays on or off, with an svg: lit while @p pushed, and a press flips it
COREPLUGINS_API bool pushButtonIconicSvg(
    const ButtonType type, const std::string& iconLabel, const MR::Vector2f& iconSize, const char* buttonLabel,
    const MR::Vector2f& buttonSize, bool& pushed, const char* tooltip = nullptr, const char* disableReason = nullptr,
    const ImGuiKey key = ImGuiKey_None, const bool considerPressedKey = false );

// A button of the quick access panel that carries an svg of its own, sized from the file. The palette of
// the ribbon answers the mouse as it does on the neighbours, and `styleName`, where one is given, says
// the ground it stands on at rest. It draws no tooltip, a disabled one neither: ask
// ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) after it and draw ribbonItemTooltip.
// `corners` are the ones rounded: a part of another button is square where it meets it, as the drop part
// of a ribbon button is. `active` lights it as the ribbon lights a button whose list is open.
COREPLUGINS_API bool quickAccessIconButton(
    const std::string& iconFile, const MR::Vector2f& buttonSize, const char* id, const bool enabled = true,
    const std::string& styleName = {}, const ImDrawFlags corners = ImDrawFlags_RoundCornersAll,
    const bool active = false );

// The tooltip the ribbon draws for its own buttons, for one drawn by hand: the caption, under it
// @p description in the dimmed colour, and @p disableReason in red, as the ribbon writes it
COREPLUGINS_API void ribbonItemTooltip(
    const MR::MenuItemInfo& info, const std::string& description, const std::string& disableReason = {} );

// Edge of screen a panel stands at, which its tab hides it towards
enum class PanelEdge
{
    Left,
    Right,
    Top
};

// Tab that opens and closes a panel at @p edge, a window of its own centred at @p center (scaled px of
// main viewport). Chevron points to edge while panel is open and away from it once closed; true on click
COREPLUGINS_API bool panelToggleTab( const char* id, const PanelEdge edge, const bool open, const ImVec2& center );
// Size of that tab, scaled: long side along edge
COREPLUGINS_API ImVec2 panelToggleTabSize( const PanelEdge edge );

// The state ImGui itself is in for the button of this id, which is the one to draw: hovered and active
// are of the frame being built, since ImGui carries them over from the hit test of the last one.
COREPLUGINS_API ButtonState
buttonState( const char* buttonLabel, const bool selected = false, const bool disabled = false );

// The style a button of this type and state is drawn with, named after the suffixes of the styles json:
// <Type>Button, ...HoveredButton, ...PressedButton, ...PressedHoveredButton, ...ActiveButton,
// ...DisabledButton, each of them overridden over the scene by the same name under "Viewer". A state
// the json says nothing about falls back to the nearest one it does, and in the end to the plain style:
// this is what keeps the older types, which have no look of their own per state, drawn as they were.
//
// Needed apart from the drawing to measure a caption under the very font the button uses.
COREPLUGINS_API std::string getStyleButton( const ButtonType type, const ButtonState state = ButtonState::Default );

// Minimum width (scaled px) so every equal-width segment fits the widest label in the active locale;
// size fixed-width containers (dialogs) by this so labels don't clip in longer languages.
COREPLUGINS_API float segmentedSwitcherPreferredWidth( const std::vector<std::string>& labels );

// Segmented mode switcher (Figma): `size` is unscaled (scaled internally), width <= 0 fills available;
// `value` is the selected index. Optional `disableReasons`/`tooltips` are index-aligned with `labels`.
COREPLUGINS_API bool modeSwitcher(
    const char* strId, const std::vector<std::string>& labels, int& value, const MR::Vector2f& size,
    const std::vector<std::string>& disableReasons = {}, const std::vector<std::string>& tooltips = {} );

// Push-mode segmented switcher: any subset of segments can be active at once. `pushed[i]` toggles on
// click (resized to `labels`); returns true on a toggle. Other params as modeSwitcher.
COREPLUGINS_API bool pushSwitcher(
    const char* strId, const std::vector<std::string>& labels, std::vector<bool>& pushed, const MR::Vector2f& size,
    const std::vector<std::string>& disableReasons = {}, const std::vector<std::string>& tooltips = {} );

// heightUnscaled is the track height in unscaled px (scaled internally by the switcher).
COREPLUGINS_API bool jawsSwitcher(
    JawType& jawType, float heightUnscaled = getSegmentedSwitcherHeightUnscaled(),
    const std::function<void( const JawType jawType )> onSelectCallback = nullptr,
    const std::function<void( const JawType jawType )> onUnselectCallback = nullptr );

// jawsSwitcher-specific preferred width (Upper/Lower jaw labels). See segmentedSwitcherPreferredWidth.
COREPLUGINS_API float jawsSwitcherPreferredWidth();

// Upper, lower or both jaws; a segment is disabled while its jaws are missing or the active plugins
// take one jaw. Returns true on a change. heightUnscaled as in jawsSwitcher, `tooltip` for every segment.
// `liveOnly` draws segments that can be pressed and no others, and nothing at all when fewer than two are
// left: the short form of a dialog.
COREPLUGINS_API bool jawChoiceSwitcher(
    ActiveJaw::Choice& choice, float heightUnscaled = getSegmentedSwitcherHeightUnscaled(),
    const std::string& tooltip = {}, const bool liveOnly = false );
// What a jaw choice is called, the word the switcher writes on its segment. For a caller that says which
// jaw is active rather than letting it be picked - the heading of a dialog section, say
COREPLUGINS_API std::string jawChoiceName( const ActiveJaw::Choice choice );

// jawChoiceSwitcher-specific preferred width. See segmentedSwitcherPreferredWidth.
COREPLUGINS_API float jawChoiceSwitcherPreferredWidth();

// Tabs of a dialog, used as the ImGui pair is. endTabBar draws the lines under the bar, so leaving one
// early leaves the selected tab unmarked for that frame
COREPLUGINS_API bool beginTabBar( const char* strId, const ImGuiTabBarFlags flags = 0 );
// The same bar told what its tabs will be called: the padding of the design is kept while the captions
// fit the bar at it and given up down to the smallest one when they do not. ImGui would otherwise clip
// every caption of the bar rather than the longest, which a locale with longer words runs into on one
// monitor and not on another.
COREPLUGINS_API bool beginTabBar(
    const char* strId, const std::vector<std::string>& labels, const ImGuiTabBarFlags flags = 0 );
COREPLUGINS_API void endTabBar();
COREPLUGINS_API bool beginTabItem( const char* label, bool* pOpen = nullptr, ImGuiTabItemFlags flags = 0 );
COREPLUGINS_API void endTabItem();

COREPLUGINS_API bool collapsingHeader( const char* label, const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_None );

COREPLUGINS_API bool combo(
    const char* label, int* value, const std::vector<std::string>& options, bool showPreview = true,
    const std::vector<std::string>& tooltips = {}, const std::string& defaultText = "Not selected" );

// A combo of which several options may be chosen: a checkbox per option in the list, which stays open while they
// are ticked, and the chosen ones named in the box, @p noneText when none is. @p checked holds one flag per option.
// @p listOpen, when given, says whether the list is open this frame - for a caller that acts once it is closed
COREPLUGINS_API bool comboCheckboxes(
    const char* label, const std::vector<std::string>& options, std::vector<bool>& checked, const std::string& noneText,
    bool* listOpen = nullptr );

// A field of text, with its caption beside it as the design draws one: MR::UI::inputText under the
// InputText style. Everything after "##" in the label is the id alone, as everywhere in ImGui
COREPLUGINS_API bool inputText( const char* label, std::string& text, const ImGuiInputTextFlags flags = 0 );
// The same field showing a value it does not take, under the InputTextReadOnly style: it can be selected and
// copied, not typed in
COREPLUGINS_API void inputTextReadOnly( const char* label, const std::string& text );

// A whole number in a field @p fieldWidth wide (scaled px), with a + and a - button after it and its caption beside
// them, as the design draws one; the value is kept within [minValue, maxValue]
COREPLUGINS_API bool inputIntStepper(
    const char* label, int& value, const int minValue, const int maxValue, const float fieldWidth );

// The same field over several lines; size is ImGui's, {0, 0} leaving it the height of one line
COREPLUGINS_API bool inputTextMultiline(
    const char* label, std::string& text, const ImVec2& size = {}, const ImGuiInputTextFlags flags = 0 );

// combo() over the values of an enum, from 0 without gaps, named by `optionNames` in order or else as in the code.
template <typename EnumType>
bool comboByEnum(
    const char* label, EnumType* value, bool showPreview = true, const std::vector<std::string>& optionNames = {} )
{
    static_assert( std::is_enum_v<EnumType>, "comboByEnum takes an enum" );
    assert( value );
    assert( optionNames.empty() || optionNames.size() == magic_enum::enum_count<EnumType>() );
    if ( !value )
        return false;

    std::vector<std::string> enumNames;
    if ( optionNames.empty() )
        for ( const auto& name : magic_enum::enum_names<EnumType>() )
            enumNames.emplace_back( name );

    int index = static_cast<int>( *value );
    if ( !combo( label, &index, optionNames.empty() ? enumNames : optionNames, showPreview ) )
        return false;
    *value = static_cast<EnumType>( index );
    return true;
}

// Render placeholder / loaded content for an AsyncLoad. Invokes onTriggerLoad when
// state is NotLoaded, onDrawLoaded when Loaded; appends `error` if non-empty.
COREPLUGINS_API void drawAsyncLoad(
    AsyncLoad& load, const std::function<void()>& onTriggerLoad, const std::function<void()>& onDrawLoaded,
    const char* loadingText = nullptr );

// Combo whose contents are produced asynchronously (e.g. list fetched on first open).
// Styling matches the static `combo(label, int*, options)` overload above.
COREPLUGINS_API void comboAsyncLoad(
    const char* label, const std::string& previewText, AsyncLoad& load, const std::function<void()>& onTriggerLoad,
    const std::function<void()>& onDrawOptions );

// A slider of ours. ImGui draws it, and the value is written on the frame itself, without the plate
// MRUIStyle draws under it. Reports the new value to the log. The format is the one of ImGui and of a
// unitless slider of MeshLib; a unit, when the value has one, belongs in it - "%d microns" and the like.
COREPLUGINS_API bool slider(
    const char* label, float& value, float min, float max, const char* format = "%.3f",
    ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp, std::optional<float> height = cSliderHeight );
COREPLUGINS_API bool slider(
    const char* label, int& value, int min, int max, const char* format = "%d",
    ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp, std::optional<float> height = cSliderHeight );
// slider() over an angle kept in radians, as the geometry keeps it, shown and dragged in degrees - "%.0f°" by default
COREPLUGINS_API bool angleSlider(
    const char* label, float& radians, float minRadians, float maxRadians, const char* format = "%.0f°",
    std::optional<float> height = cSliderHeight );
// A range on one track: two grabs, the start and the end, which stop at each other rather than pass, and the span
// between them lit; written "from-to" on the frame, the caption right of it as slider() writes its own. Returns true
// while the user changes it; ImGui::IsItemActivated / IsItemDeactivatedAfterEdit after it tell the drag apart
COREPLUGINS_API bool rangeSlider(
    const char* label, int& from, int& to, int min, int max, std::optional<float> height = cSliderHeight );
// The same over floats, moving freely; `format` writes each end, "%.0f" for whole degrees and the like
COREPLUGINS_API bool rangeSlider(
    const char* label, float& from, float& to, float min, float max, const char* format = "%.2f",
    std::optional<float> height = cSliderHeight );
// What the caption of a slider takes beside it, scaled px: the caption up to "##" in the smaller font slider() writes
// it with, and the spacing before it. ImGui::SetNextItemWidth( -sliderCaptionWidth( label ) ) gives the slider the
// rest of the row
COREPLUGINS_API float sliderCaptionWidth( const char* label );
// The widest of these: sliders standing one under another take the rest of the row less it, and so one width
COREPLUGINS_API float sliderCaptionWidth( const std::vector<std::string>& labels );

// A number in a box, dragged or typed into: the slider without the grab and the track, for a value the
// design draws as a plain field. The caption stands to the right of the box, where ImGui puts it.
// min and max both 0 leave the value unbounded
COREPLUGINS_API bool drag(
    const char* label, float& value, const float speed, const float min, const float max, const char* format = "%.2f",
    std::optional<float> height = cSliderHeight );

// `overridingStyle` goes over the state, for a caller whose box differs from every other one: the lock
// in the table of Open Case, whose rows are exactly as tall as their text.
COREPLUGINS_API bool checkbox( const char* label, bool* value, const std::string& overridingStyle = {} );

// The height the box of a checkbox takes, in scaled px: measured under its own style, which pads the
// font by less than a dialog does, so a caller laying out a row around one cannot work it out itself
COREPLUGINS_API float checkboxHeight();

// The same for a value that is not a bool of its own: a flag of a mask, a setting behind a pair of calls.
// The requirement keeps a style named as a literal in the overload above, where it binds Setter exactly.
template <typename Getter, typename Setter>
    requires requires( Getter get, Setter set ) { set( get() ); }
bool checkbox( const char* label, Getter get, Setter set )
{
    bool value = get();
    const bool changed = checkbox( label, &value );
    set( value );
    return changed;
}

// One of several, the same four states as a checkbox: `value` holds the choice, `valButton` is this one.
// `overridingStyle` goes over the state, as it does for a checkbox.
COREPLUGINS_API bool radioButton(
    const char* label, int* value, int valButton, const std::string& overridingStyle = {} );
// And for a choice that is not an int of its own, where the caller only says whether this one is it.
COREPLUGINS_API bool radioButton( const char* label, bool selected );

// A line across the dialog, in the colour of the design. A line with a title on it is a header of a
// block - sectionHeaderInline below - and not a separator, which is why no text is passed here.
// The drawing itself lives in ImGuiHelpers - this is the styled wrapper of it. spacingAfter names the
// gap under the line in unscaled px, for a caller whom ItemSpacing of the window does not suit
COREPLUGINS_API void separator( const bool compact = false, const std::optional<float> spacingAfter = {} );

// What a dialog remarks rather than asks: a line of explanation where a tooltip would not be looked
// for, smaller and paler than what it stands by
COREPLUGINS_API void hintText( const std::string& text );

// The header of a block of a dialog: a divider and the title under it, the title written as a remark.
// The first block passes withDivider false - no line on top of a dialog.
COREPLUGINS_API void sectionHeader( const std::string& title, const bool withDivider = true );

// The other one: the title first and the line from it to the right edge, on the same row. For a block
// that opens a dialog, where a line over the title would stand against the top of the window.
// compact is passed on to separator, for a window that spaces its own blocks.
COREPLUGINS_API void sectionHeaderInline( const std::string& title, const bool compact = false );

// A line with an icon on it - an info mark, as separatorWithInfo draws. compact keeps the spacing of the window, as
// separator does: no block spacing of the ribbon over and under the line, and no padding of the cells it is laid out in
COREPLUGINS_API void separatorIconic(
    const std::string text, const MR::Vector2f& iconSizeUnscaled, std::function<void()> drawIconCallback,
    bool textFirst = true, const bool compact = false );

COREPLUGINS_API void separatorWithInfo( const char* infoTooltip, const char* text = "", const bool compact = false );

// An svg of the design drawn as a layout item of its own: as tall as it is asked to be and as wide as
// the file's proportions make it, repainted through its own alpha. Without a colour it takes the one
// the text around it is written in, so a SameLine puts that text beside an icon of the same ink.
COREPLUGINS_API void icon(
    const std::string& iconFile, const float heightUnscaled = cHintIconHeightUnscaled,
    const std::optional<MR::Color>& color = {} );

// The key a hint names - A, Alt, Next - in the frame of the design: the size it measured, or one that
// fits the text when `sizeUnscaled` is zero. Only a frame, nothing happens when it is clicked.
COREPLUGINS_API void hintKey( const std::string& text, const MR::Vector2f& sizeUnscaled = cHintKeySizeUnscaled );

// The mark of the application, fitted into the box in the proportions of its own file and centred in
// it; the box is what is laid out, whatever shape the mark turns out to be. Returns false when the file
// is not there, so that a caller can lay out without it.
//
// An svg rather than the raster the ribbon used to load: the icons an account sends arrive in the user
// resource folder, and on the desktop only svg is looked for there - a png logo can be replaced by an
// installer and by nothing else. The colour stays in the file for the same reason: an account brings
// its own mark, which need not be of one colour.
COREPLUGINS_API bool logoImage( const ImVec2& boxScaled );

// The wide logo - the mark and the name of the application - at the height given, laid out in its own
// proportions; without one the mark alone is drawn at that height. Both files are what an account
// replaces through the configuration service, so whoever loads them takes the names from here. The mark is named in
// BasicUtils, where AppTheme reads it for the icon of the application, below this project
inline constexpr const auto& cLogoIcon = AppTheme::cLogoIcon;
inline constexpr char cWideLogoIcon[] = "horizontal_logo_white.svg";
inline constexpr float cMarkInWideLogoRatio = 1.9f; // how wide the box of the mark stands for the wide one
COREPLUGINS_API bool wideLogoImage( const float heightScaled );
COREPLUGINS_API bool hasWideLogo();

// Whether there is a mark to draw at all, for a caller that lays out a row before it draws it and
// would otherwise leave a gap where nothing appears.
COREPLUGINS_API bool hasLogo();

COREPLUGINS_API void infoImage();
// to show info tooltip
COREPLUGINS_API void infoImageWithTooltip( const char* infoTooltip );

COREPLUGINS_API float infoImageSize();

COREPLUGINS_API void setInfoTooltipIfHovered( const char* infoTooltip );
// Panel of hints as tooltip over last item: content too rich for text, kept out of dialog's height
COREPLUGINS_API void infoFrameTooltipIfHovered( const std::function<void()>& drawContent );
// The same panel in place, on the plate plugins draw their info panel with; a dialog may hold several
COREPLUGINS_API void infoFrame( const std::function<void()>& drawContent );

// A colour a style carries for a drawing that picks it up itself instead of letting the style push it.
// Read at every call: a theme can change while the application runs.
COREPLUGINS_API MR::Color styleColor( const std::string& styleName, const ImGuiCol_ key );

// And the same for a colour ImGui has no slot for - an icon, the disc under it: one of the names in
// HelpersUI::Style::ourColorKeyMap. Such a colour is never pushed, only read.
COREPLUGINS_API MR::Color styleColor( const std::string& styleName, const std::string& key );

// The same for a number of the style - "FrameRounding", "FrameBorderSize" and the like: the number
// applying the style would put into ImGui, scaled where that parameter is scaled at all.
COREPLUGINS_API float styleFloat( const std::string& styleName, const std::string& parameter );

// And as the json writes it, which is seldom what a drawing wants: only a caller measuring in unscaled
// units, before anything is drawn, as a widget works out its own size.
COREPLUGINS_API float styleFloatUnscaled( const std::string& styleName, const std::string& parameter );

// FontSize of style, scaled to screen as ImGui scales pushed font; nullopt if style names none
COREPLUGINS_API std::optional<float> styleFontSize( const std::string& styleName );

// The colour of a dialog header alone, for one painted through neither of the two ways above - a menu
// bar, say.
COREPLUGINS_API MR::Color dialogHeaderColor();

// The outline of a zone a file may be dropped into: solid arcs at the corners, dashed along the edges.
// Everything here is in pixels of the screen, already scaled, as the drawing that calls it works in.
COREPLUGINS_API void drawDashedRoundedRect(
    ImDrawList* drawList, const ImVec2& min, const ImVec2& max, unsigned int color, float rounding, float thickness,
    float dashLen, float gapLen );

// Draws `text` with a filled background behind it on the current ImGui row.
// `padding` and `rounding` (corner radius) are unscaled px — scaled internally.
COREPLUGINS_API void textOnBackground(
    const char* text, const MR::Color& backgroundColor, const MR::Vector2f& padding, float rounding );

// A table of a dialog, standing on the plate of the design. ImGui rounds a table nowhere - it frames
// one with rounding 0 and grounds a header with a plain cell rect - so the ground, the header strip
// and the frame are drawn here instead, rounded, and ImGui is left the rules between the cells.
// size is the room the table takes, zero width meaning the rest of the line; headerHeight is the
// height of the header row, 0 for a table without one. Outer borders are dropped, inner ones added.
COREPLUGINS_API bool beginDialogTable(
    const char* id, const int columnsCount, const ImGuiTableFlags flags, const ImVec2& size, const float headerHeight );

// Closes what beginDialogTable opened and frames it. Call only when beginDialogTable returned true
COREPLUGINS_API void endDialogTable();
// The clickable row of a dialog table, in the colours of cDialogTableRowStyle; true on a click
COREPLUGINS_API bool dialogTableRowSelectable( const char* label, const bool selected );

// Room a combo takes beside the text it shows: the padding before that text and the arrow after it,
// as MR::UI::combo lays them out. For a caller sizing a column or a cell to fit what it will write
COREPLUGINS_API float comboExtraWidth();

// A note of a dialog: one line on a plate of its own, for what a control needs said where a tooltip
// would not be looked for. Colours, corner and padding come from the DialogNote style
COREPLUGINS_API void note( const std::string& text );

// A note with a mark: the icon, what the note is about, the count in bold, and the rest of the line
// after it. Without a colour
// the icon keeps the one of its own file, which a mark that carries one - a warning in orange - needs.
// The plate is the PanelNote style; notePlateSize measures the same thing without drawing it, for a
// caller that reserves the room first.
COREPLUGINS_API MR::Vector2f notePlateSize(
    const std::string& iconFile, const std::string& prefix, const std::string& count, const std::string& text );
COREPLUGINS_API void notePlate(
    const std::string& iconFile, const std::string& prefix, const std::string& count, const std::string& text,
    const std::optional<MR::Color>& iconColor = {} );
// ---------------------------------------------------------------------------
// Mobile-aware multiline text input, implemented in SIUIElementsMobileInput.cpp
// ---------------------------------------------------------------------------

// Drop-in for `ImGui::InputTextEx` with the multiline flag that transparently
// falls back to a native HTML modal on WASM builds in a mobile browser
// (where ImGui InputText cannot receive OS-keyboard input on the canvas).
//
// - Desktop / non-mobile: forwards to ImGui::InputTextEx with the same buffer.
//   The caller-side buffer resize happens through an internal
//   ImGuiInputTextFlags_CallbackResize hook — no need to pass a resize callback.
// - Mobile browser: the field is drawn read-only; on tap the modal opens with
//   the current buffer content; on OK the buffer is resized/copied and the
//   next call to this function returns true.
//
// `alive` — weak reference to a lifetime sentinel owned by the caller. The
// mobile modal delivers its result asynchronously (next frame or later); the
// caller must hold a `std::shared_ptr<int>` member and pass a weak_ptr to it
// here. If the widget is destroyed while the modal is open the callback
// silently no-ops. An empty (default-constructed) weak_ptr is already
// `expired()`, so the update is skipped — that is the safe failure mode when
// a caller forgets to wire the sentinel.
//
// `userCallback` / `userData` — optional pass-through to `ImGui::InputTextEx`,
// invoked for events the caller requested via `flags` (e.g.
// ImGuiInputTextFlags_CallbackCharFilter). Buffer resize is handled internally
// and NOT forwarded to `userCallback`; do not include CallbackResize in `flags`
// — it is set automatically.
COREPLUGINS_API bool multilineInputWithMobileKeyboard(
    const char* id, const char* hint, std::vector<char>& buffer, const ImVec2& size, ImGuiInputTextFlags flags,
    const std::string& mobileModalTitle, std::weak_ptr<int> alive, ImGuiInputTextCallback userCallback = nullptr,
    void* userData = nullptr );

// Overload that owns the buffer via std::string — the common case for callers
// that already keep the text as a member of that type. Semantics match the
// std::vector<char> overload; the string is grown as ImGui asks for more room
// and the null terminator is maintained via ImGui's standard resize protocol.
COREPLUGINS_API bool multilineInputWithMobileKeyboard(
    const char* id, const char* hint, std::string& text, const ImVec2& size, ImGuiInputTextFlags flags,
    const std::string& mobileModalTitle, std::weak_ptr<int> alive, ImGuiInputTextCallback userCallback = nullptr,
    void* userData = nullptr );

// Single-line variant. Same mobile behaviour (opens the HTML modal on tap
// with a single <input> element instead of <textarea>). `size` may be
// {0, 0} to fall back to ImGui's natural item sizing, or a specific
// rectangle to constrain the widget (matches ImGui::InputTextEx).
COREPLUGINS_API bool inputWithMobileKeyboard(
    const char* id, const char* hint, std::string& text, const ImVec2& size, ImGuiInputTextFlags flags,
    const std::string& mobileModalTitle, std::weak_ptr<int> alive, ImGuiInputTextCallback userCallback = nullptr,
    void* userData = nullptr );

// -------- No-guard overloads for singleton / process-lived callers ---------
//
// The three overloads above take a `std::weak_ptr<int>` sentinel so an async
// modal callback can no-op if the caller was destroyed in the meantime. For
// plugins registered via MR_REGISTER_RIBBON_ITEM (and any widget owned by
// one) the caller lives for the whole process — the sentinel is dead weight.
// The overloads below skip it: internally they wire a static process-lived
// shared_ptr so the internal expiration check always passes.

COREPLUGINS_API bool multilineInputWithMobileKeyboard(
    const char* id, const char* hint, std::vector<char>& buffer, const ImVec2& size, ImGuiInputTextFlags flags,
    const std::string& mobileModalTitle, ImGuiInputTextCallback userCallback = nullptr, void* userData = nullptr );

COREPLUGINS_API bool multilineInputWithMobileKeyboard(
    const char* id, const char* hint, std::string& text, const ImVec2& size, ImGuiInputTextFlags flags,
    const std::string& mobileModalTitle, ImGuiInputTextCallback userCallback = nullptr, void* userData = nullptr );

COREPLUGINS_API bool inputWithMobileKeyboard(
    const char* id, const char* hint, std::string& text, const ImVec2& size, ImGuiInputTextFlags flags,
    const std::string& mobileModalTitle, ImGuiInputTextCallback userCallback = nullptr, void* userData = nullptr );

} // namespace SI::UI
