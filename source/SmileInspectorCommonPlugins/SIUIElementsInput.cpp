#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIStyleGuards.h"

#include "MRViewer/MRUIStyle.h"
#include "MRViewer/MRUITestEngine.h"

#include <imgui.h>

#include <charconv>

namespace SI::UI
{

namespace
{

// ImGui draws the caption in the colour of what is typed; the design has it quieter and smaller, so the
// field is given an id alone and the caption is drawn here, beside the top line of it
void sDrawCaption( const std::string& caption )
{
    if ( caption.empty() )
        return;
    ImGui::SameLine( 0.f, ImGui::GetStyle().ItemInnerSpacing.x );
    ImGui::AlignTextToFramePadding();
    // the size before the scale of the interface: ImGui multiplies it by FontScaleDpi itself
    ImGui::PushFont( ImGui::GetFont(), cLabelFontSize );
    ImGui::PushStyleColor( ImGuiCol_Text, styleColor( cInputTextStyle, "LabelColor" ) );
    ImGui::TextUnformatted( caption.c_str() );
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

// What the field is addressed by, with nothing of the caption left in it
std::string sFieldId( const std::string& label )
{
    return label.starts_with( "##" ) ? label : "##" + label;
}

// A field whose caption is drawn by us is hidden from the test engine along with it, since
// MR::UI::inputText names its entry after the label it is handed. True when a scenario wrote `name`
bool sTextOverriddenByTest( const std::string& name, std::string& text )
{
    const auto written = MR::UI::TestEngine::createValue( name, text );
    if ( !written || *written == text )
        return false;

    text = *written;
    return true;
}

} // namespace

bool inputText( const char* label, std::string& text, const ImGuiInputTextFlags flags )
{
    HelpersUI::WithStyle styleGuard( cInputTextStyle );

    // field and caption as one item, so a tooltip of the caller answers to either of them
    ImGui::BeginGroup();
    const std::string labelStr = label;
    const auto caption = labelStr.substr( 0, labelStr.find( "##" ) );
    const std::string fieldId = sFieldId( labelStr );
    // the name a scenario addresses goes with the caption, so it is registered here
    bool changed = fieldId != labelStr && sTextOverriddenByTest( labelStr, text );
    changed |= MR::UI::inputText( fieldId.c_str(), text, flags );
    sDrawCaption( caption );
    ImGui::EndGroup();
    return changed;
}

void inputTextReadOnly( const char* label, const std::string& text )
{
    HelpersUI::WithStyle styleGuard( cInputTextReadOnlyStyle );

    // field and caption as one item, as inputText makes them
    ImGui::BeginGroup();
    const std::string labelStr = label;
    // ImGui takes a buffer it could write: a copy, which read-only it leaves as it is
    std::string shown = text;
    MR::UI::inputText(
        sFieldId( labelStr ).c_str(), shown, ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll );
    sDrawCaption( labelStr.substr( 0, labelStr.find( "##" ) ) );
    ImGui::EndGroup();
}

bool inputIntStepper( const char* label, int& value, const int minValue, const int maxValue, const float fieldWidth )
{
    const std::string labelStr = label;
    const auto caption = labelStr.substr( 0, labelStr.find( "##" ) );

    // field, buttons and caption as one item, so a tooltip of the caller answers to any of them
    ImGui::BeginGroup();
    ImGui::PushID( sFieldId( labelStr ).c_str() );

    // what the caller had: a change is reported only when the value, kept within its bounds, differs from it
    const int previous = value;
    float side = 0.f;
    {
        HelpersUI::WithStyle styleGuard( cInputTextStyle );
        // The number centred in its field, as the design has it, which ImGui::InputInt does not do; and no step
        // buttons of ImGui's own - they come after the field, + before -. A text that is no number yet, as an
        // emptied field, leaves the value as it was
        std::string text = std::to_string( value );
        if ( MR::UI::inputTextCentered( "##value", text, fieldWidth, ImGuiInputTextFlags_CharsDecimal ) )
        {
            int typed = 0;
            const auto [end, error] = std::from_chars( text.data(), text.data() + text.size(), typed );
            if ( error == std::errc() && end == text.data() + text.size() )
                value = typed;
        }
        side = ImGui::GetItemRectSize().y;
    }

    // square buttons as tall as the field
    const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
    ImGui::SameLine( 0.f, spacing );
    if ( button( ButtonType::Tertiary, "+##increase", { side, side } ) )
        ++value;
    ImGui::SameLine( 0.f, spacing );
    if ( button( ButtonType::Tertiary, "-##decrease", { side, side } ) )
        --value;
    ImGui::PopID();

    {
        HelpersUI::WithStyle styleGuard( cInputTextStyle );
        sDrawCaption( caption );
    }
    ImGui::EndGroup();

    value = std::clamp( value, minValue, maxValue );
    return value != previous;
}

bool inputTextMultiline( const char* label, std::string& text, const ImVec2& size, const ImGuiInputTextFlags flags )
{
    HelpersUI::WithStyle styleGuard( cInputTextStyle );

    ImGui::BeginGroup();
    const std::string labelStr = label;
    const auto caption = labelStr.substr( 0, labelStr.find( "##" ) );
    const std::string fieldId = sFieldId( labelStr );
    bool changed = fieldId != labelStr && sTextOverriddenByTest( labelStr, text );
    changed |= MR::UI::inputTextMultiline( fieldId.c_str(), text, size, flags );
    sDrawCaption( caption );
    ImGui::EndGroup();
    return changed;
}

} // namespace SI::UI
