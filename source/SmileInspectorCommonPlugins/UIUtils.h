#pragma once
#include "exports.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace ImGuiHelpers
{

// How wide a tooltip is allowed to grow before it wraps, unscaled px: the width of a dialog of the
// design, so that a plate standing beside one reads as a part of it rather than as a window of its own
inline constexpr float cTooltipMaxWidthUnscaled = 340.f;

// A caption wider than its button, less the padding, goes onto more lines, broken between words as buttonIconicSvg
// breaks one, each line centred on its own and the block over the middle of the button, whatever its height
COREPLUGINS_API bool button(
    const char* buttonLabel, const MR::Vector2f& buttonSize, const char* tooltip = nullptr,
    const char* disableReasonText = nullptr, const ImGuiKey key = ImGuiKey_None, const bool considerPressedKey = false,
    const bool defaultBtnParams = false );

COREPLUGINS_API bool buttonUnique(
    const char* buttonLabel, const MR::Vector2f& buttonSize, int& value, int ownValue, const char* tooltip = nullptr,
    const char* disableReasonText = nullptr, const ImGuiKey key = ImGuiKey_None,
    const bool considerPressedKey = false );

// toggleable button with a text label
COREPLUGINS_API bool pushButton(
    const char* buttonLabel, const MR::Vector2f& buttonSize, bool& pushed, const char* tooltip = nullptr,
    const char* disableReasonText = nullptr, const ImGuiKey key = ImGuiKey_None,
    const bool considerPressedKey = false );

// A toggle drawn as nothing but one of two svg icons, by their resource names: `onIcon` while pushed, `offIcon`
// otherwise; imageSize is already scaled px. The caller keeps the state and flips it on a click
COREPLUGINS_API bool imagePushButton(
    const char* id, const MR::Vector2f& imageSize, const bool pushed, const bool hovered,
    const std::filesystem::path& offIcon, const std::filesystem::path& onIcon, const ImVec4& hoverColor );

// A line across the dialog with the text at its left end. Carries no style of its own - the caller
// pushes one, the way SI::UI::sectionHeaderInline does. compact leaves it with the spacing of the
// dialog instead of the block spacing of the ribbon, which MeshLib adds when ItemSpacing is smaller.
// spacingAfter names the gap under the line in unscaled px, and makes it compact either way, so that
// the gap named is the one under it. Spacing of the closing Dummy is taken back for every caller alike
COREPLUGINS_API void separator(
    const std::string& text = "", const bool compact = false, const std::optional<float> spacingAfter = {} );

// A line of lineColor under the whole tab bar being filled, and one of accentColor under the selected tab
// alone. Call between the last tab and EndTabBar: a tab knows its place only once submitted. ImGui draws
// neither where the design wants it - its own line is wider than the bar, its accent is along the top
COREPLUGINS_API void drawTabBarUnderline( const ImU32 lineColor, const ImU32 accentColor, const float thickness );

// EK: we don't use MR::UI::setTooltipIfHovered inside, since it changes explicitly some styles
COREPLUGINS_API void setTooltipIfHovered(
    const char* tooltip, const float maxWidthUnscaled = cTooltipMaxWidthUnscaled );
// Tooltip of any content over last item; window takes style caller pushed
COREPLUGINS_API void tooltipIfHovered( const std::function<void()>& drawContent );

// TODO: think how to move these methods to SI::UI
// with predefined style
// Tooltip of a button: the info text first, the reason it is blocked below it in the disabled colour -
// the way the ribbon shows both. Either part may be empty.
COREPLUGINS_API void setTooltipAndDisableReasonIfHovered( const char* tooltip, const char* disableReason );

COREPLUGINS_API void setDisabledTooltipIfHovered( const char* tooltip );
// with predefined style
COREPLUGINS_API void setEnabledTooltipIfHovered( const char* tooltip );
// Our tooltip at the cursor tied to no item: for what is under it in the scene. Call once a frame while it is to show
COREPLUGINS_API void tooltipAtCursor( const char* tooltip );
// Distance at cursor in that tooltip: signed, in mm, as precise as dialogs show distances
COREPLUGINS_API void distanceTooltipAtCursor( const float millimetres );

// The clickable row of a table: spans every column, leaves the cells' buttons clickable; true on a click
COREPLUGINS_API bool tableRowSelectable( const char* label, const bool selected );

// ImGui::Button as ImGui draws it, known to the UI test engine by testEngineName, or by its label when that is null
COREPLUGINS_API bool plainButton(
    const char* label, const ImVec2& size = ImVec2(), const char* testEngineName = nullptr );
// ImGui::Selectable as ImGui draws it, known to the UI test engine as a button
COREPLUGINS_API bool selectable(
    const char* label, const bool selected = false, const ImGuiSelectableFlags flags = 0,
    const ImVec2& size = ImVec2() );
// ImGui::InvisibleButton, known to the UI test engine by testEngineName, or by its id when that is null
COREPLUGINS_API bool invisibleButton( const char* id, const ImVec2& size, const char* testEngineName = nullptr );
// ImGui::CollapsingHeader as ImGui draws it, known to the UI test engine as a value open or closed
COREPLUGINS_API bool collapsingHeader( const char* label, const ImGuiTreeNodeFlags flags = 0 );
// Text of a table cell, with a tooltip repeating it when the column clips it
COREPLUGINS_API void tableCellText( const std::string& text );

COREPLUGINS_API void setItemTooltip( const char* label, const ImU32 color );
// Tooltip/reason are taken by value because they are stored in the returned shared_ptr's deleter
// and read later (when it goes out of scope). Passing `_tr(...)` (a c_str of a temporary
// std::string) into a `const char*` parameter would dangle by then.
COREPLUGINS_API std::shared_ptr<int> setItemDisable( std::string reason = {}, std::string tooltip = {} );
COREPLUGINS_API std::shared_ptr<int> setItemHoverable( std::string tooltip );
COREPLUGINS_API std::shared_ptr<int> setItemEnablement( const bool enable );
COREPLUGINS_API std::shared_ptr<int> setItemEnablement( std::string disableReason = {} );
COREPLUGINS_API std::shared_ptr<int> setItemHoverabilityAndEnablement(
    std::string tooltip, std::string disableReason = {} );

// to fit >= 1 elements in a row in the widget
COREPLUGINS_API float calcItemWidth( int itemsNumInRow = 1 );

// True while a checkbox/radio with this label still fits next to the last drawn item.
COREPLUGINS_API bool fitsOnSameLine( const char* nextLabel );
// Puts the next checkbox/radio in the right half of the last item's row; one too long to fit from the middle stands as
// far right as it fits, and only one that fits nowhere in the row goes to the next line.
COREPLUGINS_API void sameLineInRightHalf( const char* nextLabel );

// Lowers the next item so that it stands in the middle of a row `rowHeight` tall - a checkbox or a
// field sharing a row with a button, which is the taller of them and sets the height of that row.
// Both heights are scaled px; a row shorter than the item leaves it where it is.
COREPLUGINS_API void alignItemToRowCenter( const float rowHeight, const float itemHeight );

// Widths of the fixed columns of a table of buttons filling the region: equal where the captions fit, a caption
// wider than its share keeps its own width and the rest share what is left. Without CellPadding, as ImGui takes
// them; the table is drawn with ImGuiTableFlags_NoPadOuterX, so that its edges stand where the dialog's do.
// `extraWidths` is what a button carries beside its caption - the icon of an iconic one and the room
// before it - index-aligned with the captions; what it leaves out is nothing. `styleName` is the style
// the captions are measured under, since a font of its own is what a button writes them in.
COREPLUGINS_API std::vector<float> calcButtonColumnWidths(
    const std::vector<std::string>& captions, const std::vector<float>& extraWidths = {},
    const std::string& styleName = "ButtonBaseStyle" );

// An svg drawn as a layout item of its own: as tall as it is asked to be and as wide as the file's
// proportions make it. With a colour it is repainted through its own alpha, as a mask; without one it
// keeps the colours of the file, which is what a mark of several colours needs.
COREPLUGINS_API void icon(
    const std::string& iconFile, const float heightUnscaled, const std::optional<MR::Color>& color = {} );

// Width of a single button that stands on its own: its caption in the font of its style, the frame
// padding on both sides, and `extraWidth` for whatever it carries beside the caption.
COREPLUGINS_API float calcButtonWidth(
    const std::string& caption, const float extraWidth = 0.f, const std::string& styleName = "ButtonBaseStyle" );

// created to show press SomeButton with "SomeButton" within frame
// With a size the frame is exactly that big and the text stands in the middle of it, as the design has
// the keys of a hint; without one it is as wide as the text and the padding make it.
COREPLUGINS_API void pseudoButton( const char text[], const ImU32 color, const ImVec2& size = ImVec2() );

COREPLUGINS_API bool checkPermission( const char* label );

// The label without the "[permission_...]" a caller appends to it - which is what ImGui is given, so it
// is also the id the button is known by, and whoever asks ImGui about one has to ask under this name.
COREPLUGINS_API std::string getLabelWithRemovedPermissionPart( const char* label );

COREPLUGINS_API std::string truncateText(
    const std::string& text, float truncatedWidth, bool ellipsisInTheMiddle = false );

// Parse Pseudo HTML formatted input string and convert it to set of ImGui calls to draw formatted text.
// There are lot of restrictions. See C++ file for extended help.
COREPLUGINS_API void drawPseudoHTMLText( const char* input, float wrapWidth, bool wrap = false );
COREPLUGINS_API void drawPseudoHTMLTooltip(
    const char* tooltip, const float maxWidthUnscaled = cTooltipMaxWidthUnscaled );
COREPLUGINS_API bool isCompactMode();

// Closes the popup by its id from anywhere, where ImGui::CloseCurrentPopup works only between its Begin and End.
// A popup left open but no longer drawn keeps the mouse, and the progress bar reopens it after its operation.
COREPLUGINS_API void closePopup( const char* const strId );

// ---------------------------------------------------------------------------
// Mobile browser text input
// ---------------------------------------------------------------------------

// True when running as a WASM build inside a mobile browser (iOS/Android).
// Always false on native builds and on desktop WASM.
COREPLUGINS_API bool isMobileBrowser();

struct MobileTextFormOptions
{
    std::string title;
    std::string initialValue;
    std::string placeholder;
    std::string okLabel; // empty -> "OK"
    std::string cancelLabel; // empty -> "Cancel"
    bool multiline = false;
};

// Opens a native HTML modal on top of the WebGL canvas so the user can type
// with the browser's built-in on-screen keyboard. The callback fires on the
// main thread on a following frame with the entered text on OK, or
// std::nullopt on Cancel. Returns false and does nothing when
// isMobileBrowser() is false.
//
// NOTE (iOS): the OS keyboard only pops up when .focus() runs inside a user
// gesture. Because ImGui delivers clicks one frame later, the first tap that
// opens the modal may leave the input unfocused — the user then taps into
// the input once to bring the keyboard up. Android is more lenient.
COREPLUGINS_API bool openMobileTextForm(
    const MobileTextFormOptions& opts, std::function<void( std::optional<std::string> )> callback );

// Vertical place of the icon in a button taller than itself; Top and Bottom keep the side margin.
enum class IconVAlign
{
    Top,
    Center,
    Bottom,
};

// What a buttonIconicSvg is told beyond its icon, its caption and its size, each field named at the call
struct ButtonIconicSvgParams
{
    const char* tooltip = nullptr;
    const char* disableReason = nullptr;
    // overrides the colour of the highlight, for palettes outside the styles json, such as the ribbon's MR::ColorTheme
    std::optional<MR::Color> hoverColor;
    IconVAlign iconVAlign = IconVAlign::Center;
    ImGuiKey key = ImGuiKey_None;
    bool considerPressedKey = false;
    // repaints the icon through its own alpha as a mask, leaving the caption colour alone
    std::optional<MR::Color> iconColor;
    // off where the caller writes the press itself, with what it changed - a push button its new state
    bool logPress = true;
};

// The button with an icon: `iconLabel` is an svg file name, `buttonLabel` is both the caption and the ImGui id, so
// "##hidden" draws no text. The highlight covers the whole rect with no inner spacing; sizes are scaled px. Unstyled -
// radius and colour come from the current style; a disabled button paints the icon in the caption colour when no
// iconColor is given
COREPLUGINS_API bool buttonIconicSvg(
    const std::string& iconLabel, const MR::Vector2f& iconSize, const char* buttonLabel, const MR::Vector2f& buttonSize,
    const ButtonIconicSvgParams& params );
// The same with the parameters in a row, forwarded to the one above
COREPLUGINS_API bool buttonIconicSvg(
    const std::string& iconLabel, const MR::Vector2f& iconSize, const char* buttonLabel, const MR::Vector2f& buttonSize,
    const char* tooltip = nullptr, const char* disableReasonText = nullptr,
    const std::optional<MR::Color>& hoverColor = {}, IconVAlign iconVAlign = IconVAlign::Center,
    const ImGuiKey key = ImGuiKey_None, const bool considerPressedKey = false,
    const std::optional<MR::Color>& iconColor = {} );

// The lines @p text is drawn in: its own lines, each broken between words where it gets wider than @p maxWidth;
// a single word wider than that stays a line of its own
COREPLUGINS_API std::vector<std::string> splitTextToWidth( const std::string& text, const float maxWidth );

// The lines the caption of @p buttonLabel (up to "##") takes in a button @p buttonWidth wide under the current style,
// as splitTextToWidth breaks it: the width less the padding of both sides, and less @p iconWidth and the spacing to it
// when an icon stands beside the caption; 0 for a button with no icon, or with one over or under the caption
COREPLUGINS_API std::vector<std::string> buttonCaptionLines(
    const std::string& buttonLabel, const float buttonWidth, const float iconWidth = 0.f );

// The width a button needs under the current style to show these lines of its caption, the widest of them deciding:
// the line and the padding of both sides, and @p iconWidth with the inner spacing for an icon beside the caption
COREPLUGINS_API float buttonCaptionWidth( const std::vector<std::string>& captionLines, const float iconWidth = 0.f );

// input colored text, split it by words if text size more than maxWidth
COREPLUGINS_API void inputText( const std::string& text, float maxWidth, const std::optional<MR::Color>& color = {} );

// What a text field reports of itself: whether the value changed, whether it holds the keyboard, and
// the rectangle it took - for a caller that draws beside it
struct TextFieldResult
{
    bool changed = false;
    bool active = false;
    ImVec2 min;
    ImVec2 max;
};

// A text field carrying its hint inside it, of the size asked for. It pushes no look of its own: the
// ground, the outline, the rounding and the padding are the ones the caller has pushed, the hint is
// drawn in the disabled text colour. Given shownPassword it hides what is typed and draws the eye
// that turns that flag
COREPLUGINS_API TextFieldResult inputTextField(
    const char* id, const char* hint, std::string& value, const MR::Vector2f& sizeScaled,
    bool* shownPassword = nullptr );

// ---------------------------------------------------------------------------
// Images and svg, implemented in UIUtilsImages.cpp
// ---------------------------------------------------------------------------

COREPLUGINS_API std::shared_ptr<MR::ImGuiImage> loadImGuiImage( const std::filesystem::path& file );
COREPLUGINS_API std::shared_ptr<MR::ImGuiImage> loadSVG(
    const std::filesystem::path& file, const size_t width, const size_t height );
COREPLUGINS_API std::shared_ptr<MR::ImGuiImage> loadSVG(
    const std::filesystem::path& file, bool respectScaling = true );
COREPLUGINS_API std::optional<ImVec2> getSVGNativeSize( const std::filesystem::path& file );
// return path to svg
COREPLUGINS_API std::filesystem::path getSvgFileByNameFromResource( const std::filesystem::path& file );
// A png picture by its path under resource/png - "splash.png", "toothchart/upper.png"
COREPLUGINS_API std::filesystem::path getPngFileByNameFromResource( const std::filesystem::path& file );

// Forgets every svg read so far, parsed and rasterized alike. For a caller that has just written over
// the files it reads them from: the icons an account sends arrive after the application has already
// drawn with ours, and a file whose path does not change would otherwise keep the picture of the old one.
COREPLUGINS_API void resetSVGCache();
// An icon by its resource name, rasterized to iconSize (already scaled px) - pass the proportions of
// the file, or a drawing that is not square comes out stretched. With `color` set the icon is repainted
// through its own alpha as a mask; the result is cached, so a repainted icon costs a texture once and
// not every frame.
COREPLUGINS_API std::shared_ptr<MR::ImGuiImage> loadIconSVG(
    const std::filesystem::path& iconName, const ImVec2& iconSize, const std::optional<MR::Color>& color = {} );

// constructs new image with solid color and alpha-channel from a given image (to be used as mask)
COREPLUGINS_API std::shared_ptr<MR::ImGuiImage> composeSolidImageFromMask(
    const std::filesystem::path& fileWithMask, const MR::Color& color );
// constructs new image with given solid color and alpha-channel from a given source image (to be used as mask)
COREPLUGINS_API std::shared_ptr<MR::ImGuiImage> composeSolidImageFromMask(
    const std::shared_ptr<MR::ImGuiImage> source, const MR::Color& color, const bool changeSourceAlpha = false );

} // namespace ImGuiHelpers
