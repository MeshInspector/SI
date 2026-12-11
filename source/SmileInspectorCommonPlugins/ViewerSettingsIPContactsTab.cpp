// The IP Contact tab of Settings, apart from ViewerSettingsPlugin.cpp, which grew too long to hold every tab
#include "ViewerSettingsPlugin.h"

#include "DeveloperModePlugin.h"
#include "IPContactsSettings.h"
#include "IPLabelsPlugin.h"
#include "SIUIElements.h"

#include "DataModelUtils/i18n.h"

#include "MRViewer/MRUIStyle.h"

namespace
{

// where the columns of the colour rows start, unscaled px of the design
constexpr float cColorColumn = 115.f;
constexpr float cNoteColumn = 220.f;
constexpr float cRangeFieldWidth = 50.f;
constexpr float cOffsetFieldWidth = 180.f;

// The colour a label is drawn in: the one the user picked, or that of its style while none is
MR::Color sShownColor( const std::optional<MR::Color>& picked, const char* styleName )
{
    return picked ? *picked : SI::UI::styleColor( styleName, ImGuiCol_Text );
}

// One row of the colour block: its name, the swatch and what comes after it. True when the colour was picked
bool sColorRow(
    const char* name, const char* id, std::optional<MR::Color>& picked, const char* styleName, const float menuScaling )
{
    const float rowX = ImGui::GetCursorPosX();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted( name );
    ImGui::SameLine( rowX + cColorColumn * menuScaling );
    MR::Color color = sShownColor( picked, styleName );
    const bool changed =
        MR::UI::colorEdit4( id, color, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel );
    if ( changed )
        picked = color;
    ImGui::SameLine();
    SI::UI::hintText( s_tr( "Color" ) );
    ImGui::SameLine( rowX + cNoteColumn * menuScaling );
    return changed;
}

} // namespace

void ViewerSettingsPlugin::drawIPContactsTab_( const float menuScaling )
{
    auto settings = IPContacts::settings();
    bool changed = false;

    SI::UI::sectionHeaderInline( s_tr( "Color IP Contact" ) );

    changed |=
        sColorRow( _tr( "Positive" ), "##IPContactPositive", settings.positiveColor, "IPLabel_Space", menuScaling );
    SI::UI::hintText( s_tr( "Everything above acceptable contact gap" ) );

    changed |=
        sColorRow( _tr( "In Range" ), "##IPContactInRange", settings.inRangeColor, "IPLabel_Contact", menuScaling );
    ImGui::TextUnformatted( _tr( "Acceptable Contact" ) );
    ImGui::SameLine();
    SI::UI::hintText( s_tr( "from" ) );
    ImGui::SameLine();
    ImGui::SetNextItemWidth( cRangeFieldWidth * menuScaling );
    changed |= SI::UI::drag( "##IPContactFrom", settings.acceptableFrom, 0.01f, -1.f, settings.acceptableTo );
    ImGui::SameLine();
    SI::UI::hintText( s_tr( "to" ) );
    ImGui::SameLine();
    ImGui::SetNextItemWidth( cRangeFieldWidth * menuScaling );
    changed |= SI::UI::drag( "##IPContactTo", settings.acceptableTo, 0.01f, settings.acceptableFrom, 1.f );
    ImGui::SameLine();
    SI::UI::hintText( s_tr( "mm" ) );

    changed |=
        sColorRow( _tr( "Negative" ), "##IPContactNegative", settings.negativeColor, "IPLabel_IPR", menuScaling );
    SI::UI::hintText( s_tr( "Everything below acceptable contact gap" ) );

    SI::UI::sectionHeaderInline( s_tr( "IP Settings" ) );

    // What is drawn, not only what is kept: a mode may override the choice, and the choice made here wins over it.
    // IPR Values shows every contact whatever is chosen, so there is nothing to choose while it is open
    const auto* const shownLabels = IPLabelsPlugin::instance();
    const bool shownByIpr = shownLabels && shownLabels->isForIprValues();
    int shown = int( shownLabels ? shownLabels->shownContacts() : settings.shown );
    const std::string byIprReason = s_tr( "IPR Values shows every contact while it is open" );
    // Disabled one by one: the tooltip that says why goes after each, out of the disabled scope that would fade it.
    // A tooltip and not a line under them, so that the dialog keeps its height as IPR Values opens and closes
    const auto shownRadio = [&]( const char* label, const IPContacts::ShownContacts value )
    {
        if ( shownByIpr )
            ImGui::BeginDisabled();
        const bool clicked = SI::UI::radioButton( label, &shown, int( value ) );
        if ( shownByIpr )
        {
            ImGui::EndDisabled();
            ImGuiHelpers::setDisabledTooltipIfHovered( byIprReason.c_str() );
        }
        return clicked;
    };
    // all three drawn every frame, whichever was clicked
    bool shownChanged = shownRadio( _tr( "Show severe collisions only" ), IPContacts::ShownContacts::SevereOnly );
    shownChanged |=
        shownRadio( _tr( "Show all except near zero contacts" ), IPContacts::ShownContacts::AllExceptNearZero );
    shownChanged |= shownRadio( _tr( "Show all contacts" ), IPContacts::ShownContacts::All );
    if ( shownChanged )
    {
        settings.shown = IPContacts::ShownContacts( shown );
        changed = true;
    }

    SI::UI::separator();

    changed |= SI::UI::checkbox( _tr( "Transparent Background" ), &settings.transparentBackground );
    changed |= SI::UI::checkbox( _tr( "Flyout" ), &settings.flyout );
    // The offsets serve both flyouts, the one with IPR Values below too, and so does the joint line: it runs from a
    // label flown out to its contact, and a label that stays at the contact has none to draw
    const bool anyFlyout = settings.flyout || settings.iprFlyout;
    if ( !anyFlyout )
        ImGui::BeginDisabled();
    ImGui::SetNextItemWidth( cOffsetFieldWidth * menuScaling );
    changed |= SI::UI::slider( _tr( "height offset" ), settings.flyoutHeightOffset, -10.0f, 10.0f );
    ImGui::SetNextItemWidth( cOffsetFieldWidth * menuScaling );
    changed |= SI::UI::slider( _tr( "arch offset" ), settings.flyoutArchOffset, 1.0f, 20.0f );
    changed |= SI::UI::checkbox( _tr( "Show Joint Line" ), &settings.showJointLine );
    if ( !anyFlyout )
        ImGui::EndDisabled();
    changed |= SI::UI::checkbox( _tr( "Outline Label" ), &settings.outlineLabel );
    changed |= SI::UI::checkbox( _tr( "Hide Backside Labels" ), &settings.hideBacksideLabels );
    changed |= SI::UI::checkbox( _tr( "Take into account pontics" ), &settings.includePontics );

    // IPR Values draws its values by the labels and shows every contact while it is open: whether they fly out
    // then is set apart
    SI::UI::sectionHeaderInline( s_tr( "With IPR Values" ) );
    const auto iprFlyoutLabel = s_tr( "Flyout" ) + "##IPRValues";
    changed |= SI::UI::checkbox( iprFlyoutLabel.c_str(), &settings.iprFlyout );

    auto* const labels = IPLabelsPlugin::instance();
    if ( changed )
    {
        IPContacts::setSettings( settings );
        // what the user picks here is shown, over what the workflow mode asked for; it applies the rest too
        if ( labels && shownChanged )
            labels->setShownOverride( std::nullopt );
        else if ( labels )
            labels->applySettings();
    }
    // a field being dragged changes every frame: the file is written once it is let go
    if ( !ImGui::IsAnyItemActive() )
        IPContacts::saveSettings();

    if ( labels && DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        SI::UI::separator();
        labels->drawDeveloperOptions();
    }
}
