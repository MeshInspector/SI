#pragma once
#include "exports.h"

#include "SmileInspectorBasicUtils/ColorPalette.h"

#include "MRViewer/MRColorTheme.h"
#include "MRViewer/MRRibbonFontManager.h"

#include "imgui.h"

#include <optional>

namespace HelpersUI
{

struct Style
{
    // uncomplete map, feel free to extend
    inline static const std::map<std::string, ImGuiCol_> imguiColorKeyMap = {
        { "WindowBackgroundColor", ImGuiCol_WindowBg },
        { "HeaderColor", ImGuiCol_Header },
        { "HeaderHoveredColor", ImGuiCol_HeaderHovered },
        { "HeaderActiveColor", ImGuiCol_HeaderActive },
        { "BackgroundColor", ImGuiCol_FrameBg },
        { "BackgroundHoveredColor", ImGuiCol_FrameBgHovered },
        { "BackgroundActiveColor", ImGuiCol_FrameBgActive },
        { "PopupBackgroundColor", ImGuiCol_PopupBg }, // for tooltips as well
        // a title bar - the one ImGui paints in a modal, and the one beginCustomStatePlugin draws by hand
        { "TitleBackgroundColor", ImGuiCol_TitleBg },
        { "TitleBackgroundActiveColor", ImGuiCol_TitleBgActive },
        { "ButtonColor", ImGuiCol_Button },
        { "ButtonActiveColor", ImGuiCol_ButtonActive },
        { "ButtonHoveredColor", ImGuiCol_ButtonHovered },
        { "SliderColor", ImGuiCol_SliderGrab },
        { "SliderActiveColor", ImGuiCol_SliderGrabActive },
        // a scrollbar: the groove it runs in, and the grab in its three states
        { "ScrollbarBackgroundColor", ImGuiCol_ScrollbarBg },
        { "ScrollbarColor", ImGuiCol_ScrollbarGrab },
        { "ScrollbarHoveredColor", ImGuiCol_ScrollbarGrabHovered },
        { "ScrollbarActiveColor", ImGuiCol_ScrollbarGrabActive },
        { "CheckMarkColor", ImGuiCol_CheckMark },
        { "BorderColor", ImGuiCol_Border },
        { "SeparatorColor", ImGuiCol_Separator },
        // a table: the plate a row stands on, the ground of its header, and the two weights of rule
        // ImGui draws between the cells
        { "TableRowColor", ImGuiCol_TableRowBg },
        { "TableHeaderColor", ImGuiCol_TableHeaderBg },
        { "TableBorderStrongColor", ImGuiCol_TableBorderStrong },
        { "TableBorderLightColor", ImGuiCol_TableBorderLight },
        // the plate of a tab of a dialog, which the design leaves empty. What it does draw - the line
        // under the bar and the accent under the selected tab - is drawn by us, from the two names below
        { "TabColor", ImGuiCol_Tab },
        { "TabHoveredColor", ImGuiCol_TabHovered },
        { "TabSelectedColor", ImGuiCol_TabSelected },
        { "TabDimmedColor", ImGuiCol_TabDimmed },
        { "TabDimmedSelectedColor", ImGuiCol_TabDimmedSelected },
        { "TextColor", ImGuiCol_Text },
        { "TextDisabledColor", ImGuiCol_TextDisabled },
        { "TextCursorColor", ImGuiCol_InputTextCursor },
        { "TextSelectedBackgroundColor", ImGuiCol_TextSelectedBg } };

    // Colours of ours, with no ImGui counterpart. Unlike the ImGui ones they are not pushed anywhere:
    // whoever draws the element asks the style for them by name, through SI::UI::styleColor.
    //
    // The list is here so that a name can be checked: a key nothing knows is read by nobody, and
    // scripts/check_style_names.py catches it. Add a name here when a style needs to say something the
    // ImGui vocabulary has no word for - an icon, a disc behind it, the mark of a state.
    inline static const std::vector<std::string> ourColorKeyMap = {
        "IconColor", // the icon of an element, apart from the caption beside it
        "ActiveIconColor", // the same icon over a filled ground, where it is drawn light
        "HoveredIconColor", // and the same icon with the cursor on it
        "SelectedIconColor", // and once what it stands for is there: a scan loaded into a zone
        "FolderIconColor", // the icon of a zone that takes a folder rather than a file
        "DiscColor", // the disc an icon sits on
        "DiscActiveColor", // and the same disc once the zone is filled
        "LinkColor", // a piece of text that opens something when clicked
        "RangeColor", // the span between the two grabs of a range slider
        // the caption beside an element, quieter than what the element itself says; ImGui draws both in
        // ImGuiCol_Text, so an element wanting this one draws its caption by hand
        "LabelColor",
        // the tooth chart: outline of a tooth shows cursor, press and caller's mark; number keeps its colour
        "HoveredBorderColor",
        "PressedBorderColor",
        "RangeHighlightColor", // the ground under a run of teeth the caller marks out
        "SelectedBorderColor", // outline of a tooth the caller has marked
        "SelectedHoveredBorderColor", // and of that marked tooth under cursor and under press
        "SelectedPressedBorderColor",
        "StatusTextColor", // the number of a tooth standing on a ground its status has coloured
        "FadedToothColor", // ground of a tooth the caller faded - hidden, say - tinting its plain texture
        // the accent under the selected tab. ImGui has ImGuiCol_TabSelectedOverline, but it draws along
        // the top edge of the tab and there is no flag to move it, so we draw this one ourselves
        "TabAccentColor",
        "TabBarLineColor", // and the line under the whole bar, drawn by us for the same reason
    };
    inline static constexpr char iconColorKey[] = "IconColor";

    // uncomplete list, feel free to extend
    inline static const std::vector<std::string> imguiStyleParamKeyMapSupportScaling = {
        "FrameRounding", "FrameBorderSize",  "WindowRounding",  "ItemSpacing",      "ItemInnerSpacing", "FramePadding",
        "WindowPadding", "WindowBorderSize", "PopupBorderSize", "GrabMinSize",      "GrabRounding",     "PopupRounding",
        "CellPadding",   "TabBarBorderSize", "ScrollbarSize",   "ScrollbarRounding" };

    inline static const std::vector<std::string> imguiStyleParamKeyMap = { "DisabledAlpha" };

    // uncomplete map, feel free to extend
    inline static const std::map<std::string, MR::ColorTheme::RibbonColorsType> ribbonColorKeyMap = {
        { "RibbonBackgroundColor", MR::ColorTheme::RibbonColorsType::Background },
        { "RibbonSelectedObjectFrame", MR::ColorTheme::RibbonColorsType::SelectedObjectFrame },
        { "RibbonFrameBackground", MR::ColorTheme::RibbonColorsType::FrameBackground } };

    // prebuilt fonts
    inline static const std::map<std::string, MR::RibbonFontManager::FontType> fontsKeyMap = {
        { "Default", MR::RibbonFontManager::FontType::Default },
        { "Small", MR::RibbonFontManager::FontType::Small },
        { "SemiBold", MR::RibbonFontManager::FontType::SemiBold },
        { "Big", MR::RibbonFontManager::FontType::Big },
        { "BigSemiBold", MR::RibbonFontManager::FontType::BigSemiBold },
        { "Headline", MR::RibbonFontManager::FontType::Headline },
        { "Icons", MR::RibbonFontManager::FontType::Icons },
        { "Monospace", MR::RibbonFontManager::FontType::Monospace } };

    // Note: use in() and out() pairly. Best solution - use guards, finalizing macroses etc.
    // Applies style
    COREPLUGINS_API void in();
    // Restores saved style
    COREPLUGINS_API void out();

    // reads this style from a Json node
    void readJson( const Json::Value& root );

    // Read an ImGui color that was defined for this style in JSON.
    // Returns std::nullopt if the style does not define this color.
    // Useful for callers that need the color without pushing/popping the style
    // (e.g. rendering non-ImGui UI like an HTML overlay for the WASM build).
    COREPLUGINS_API std::optional<MR::Color> tryGetImGuiColor( ImGuiCol_ col ) const;

    // A number the style sets, as the json writes it - unscaled, whether or not applying it would scale.
    // For a caller that measures with it rather than letting the style push it: a widget works out its
    // own size before it is drawn, where ImGui::GetStyle() still holds whatever the last style left.
    COREPLUGINS_API std::optional<float> tryGetStyleParam( const std::string& parameter ) const;

    // The same number as applying the style would put into ImGui: scaled, but only for the parameters
    // that are scaled at all - DisabledAlpha is a share and stays as written. Which of them scale is
    // this class's business, not the caller's.
    COREPLUGINS_API std::optional<float> tryGetStyleParamScaled( const std::string& parameter ) const;

    // Colour of the icon on the element, when the style sets it apart from the text colour.
    // Returns std::nullopt if the style says nothing about it.
    COREPLUGINS_API std::optional<MR::Color> tryGetIconColor() const;

    // Any colour of ours by its name from ourColorKeyMap, IconColor among them
    COREPLUGINS_API std::optional<MR::Color> tryGetOurColor( const std::string& key ) const;

    // FontSize as json writes it, unscaled; nullopt if style names none
    std::optional<float> tryGetFontSize() const { return fontSize; }
private:
    struct ImGUIParameter
    {
        ImGUIParameter() = default;
        enum Type
        {
            _float,
            _bool,
            _ImVec2
        };
        union StorageUnion
        {
            StorageUnion() {};
            float floatVal;
            bool boolVal;
            ImVec2 imvecVal = { 0, 0 };
            ~StorageUnion() = default;
        };

        Type valueType = _bool;
        StorageUnion value;
    };
    // slightly unsafe accessor for ImGui::GetStyle() embed parameters
    bool* getStyleParameterBoolReference( const std::string& parameter );
    float* getStyleParameterFloatReference( const std::string& parameter );
    ImVec2* getStyleParameterVecReference( const std::string& parameter );

    // ImGui Colors (Push|Pop). A colour may be named rather than spelled out, and a name is looked up
    // when the style is applied: the theme is read after the styles and can change while the app runs.
    std::map<ImGuiCol_, ColorPalette::Spelling> imguiColorMap_;

    // colours of ours, by the name the json calls them - one of ourColorKeyMap
    std::map<std::string, ColorPalette::Spelling> ourColorMap_;

    // ImGui Style float parameters, [todo] add other types (imVec2 etc)
    std::map<std::string, ImGUIParameter> imguiStyleValues_;
    std::map<std::string, ImGUIParameter> imguiStyleValuesSupportedScaling_;
    std::map<std::string, ImGUIParameter> imguiStyleOldValues_; // to restore

    // MR Ribbon colors (MR::UI and so on)
    std::map<MR::ColorTheme::RibbonColorsType, ColorPalette::Spelling> ribbonColorMap_;
    std::map<MR::ColorTheme::RibbonColorsType, MR::Color> ribbonOldColorMap_; // to restore

    // MR Ribbon fonts
    std::optional<MR::RibbonFontManager::FontType> font;
    std::optional<MR::RibbonFontManager::FontType> oldFont;
    // optional explicit size (unscaled px) for the pushed font; without it the current size is kept
    std::optional<float> fontSize;
};

} // namespace HelpersUI
