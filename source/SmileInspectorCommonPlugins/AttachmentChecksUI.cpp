#include "AttachmentChecksUI.h"

#include "SIUIElements.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"

#include "DataModelUtils/AttachmentsCorrectness.h"

#include "MRViewer/MRRibbonConstants.h"

namespace AttachmentChecksUI
{

std::string checkLabel( const DataModel::AttachmentCheck check )
{
    switch ( check )
    {
    case DataModel::AttachmentCheck::ToothContact:
        return s_tr( "Contact with its own tooth" );
    case DataModel::AttachmentCheck::StageRange:
        return s_tr( "Empty stage range" );
    case DataModel::AttachmentCheck::OppositeJawTeeth:
        return s_tr( "Collision with the opposite jaw" );
    case DataModel::AttachmentCheck::OtherAttachments:
        return s_tr( "Collision with other attachments" );
    case DataModel::AttachmentCheck::GingivaCollision:
        return s_tr( "Collision with the gingiva" );
    case DataModel::AttachmentCheck::CloseToGum:
        return s_tr( "Too close to the gingiva" );
    case DataModel::AttachmentCheck::CloseToNeighbor:
        return s_tr( "Too close to a neighboring tooth" );
    }
    MLHelpers::fatalError( "Attachments: a check without its label" );
}

std::string checkTooltip( const DataModel::AttachmentCheck check )
{
    switch ( check )
    {
    case DataModel::AttachmentCheck::ToothContact:
        return s_tr( "An attachment that does not touch the tooth it belongs to, or is sunk into it." );
    case DataModel::AttachmentCheck::StageRange:
        return s_tr( "An availability range that puts the attachment on no stage." );
    case DataModel::AttachmentCheck::OppositeJawTeeth:
        return s_tr( "An attachment that intersects a tooth of the opposite jaw." );
    case DataModel::AttachmentCheck::OtherAttachments:
        return s_tr( "Two attachments that intersect each other." );
    case DataModel::AttachmentCheck::GingivaCollision:
        return s_tr( "An attachment that intersects the gingiva. Checking it is noticeably slower." );
    case DataModel::AttachmentCheck::CloseToGum:
        return s_tr( "An attachment closer to the gingiva than the distance set for this check." );
    case DataModel::AttachmentCheck::CloseToNeighbor:
        return s_tr(
            "An attachment closer than the distance set for this check to a neighboring tooth or to its attachments." );
    }
    MLHelpers::fatalError( "Attachments: a check without its tooltip" );
}

static std::string sCheckboxStyle( const bool checkRuns, const bool ticked )
{
    if ( checkRuns )
        return {};
    // the look of a disabled box on a box that still ticks
    return ticked ? SI::UI::cCheckboxCheckedDisabledStyle : SI::UI::cCheckboxDisabledStyle;
}

bool drawCheckExceptions( DataModel::AttachmentCheckExceptions& exceptions, const char* noChecksLabel )
{
    bool changed = false;
    bool noChecks = exceptions.noChecks();
    if ( SI::UI::checkbox( noChecksLabel, &noChecks ) )
    {
        exceptions.setNoChecks( noChecks );
        changed = true;
    }
    SI::UI::separator( true );

    const AttachmentsCorrectness::CheckSettings settings = AttachmentsCorrectness::sessionCheckSettings();
    ImGui::BeginDisabled( noChecks );
    for ( const DataModel::AttachmentCheck check : DataModel::cAttachmentChecks )
    {
        const bool checkRuns = settings.isOn( check );
        bool takesPart = !exceptions.isSwitchedOff( check );
        if ( SI::UI::checkbox( checkLabel( check ).c_str(), &takesPart, sCheckboxStyle( checkRuns, takesPart ) ) )
        {
            exceptions.setSwitchedOff( check, !takesPart );
            changed = true;
        }
        if ( checkRuns )
            ImGuiHelpers::setEnabledTooltipIfHovered( checkTooltip( check ).c_str() );
        else
            ImGuiHelpers::setEnabledTooltipIfHovered(
                _tr( "Switched off in the Checks tab: it runs for no attachment until it is switched on there." ) );
    }
    ImGui::EndDisabled();
    return changed;
}

static const char* sChecksButtonStyle( const DataModel::AttachmentCheckExceptions& exceptions )
{
    if ( exceptions.noChecks() )
        return SI::UI::cAttachmentChecksButtonNoChecksStyle;
    return exceptions.any() ? SI::UI::cAttachmentChecksButtonSomeOffStyle : SI::UI::cAttachmentChecksButtonStyle;
}

bool drawChecksButton(
    const DataModel::AttachmentCheckExceptions& exceptions, const char* id, const float size,
    const std::string& tooltip )
{
    const char* buttonStyle = sChecksButtonStyle( exceptions );
    // the flat style of an icon instead of the frame of a dialog button
    HelpersUI::WithStyle iconButtonStyle( buttonStyle );
    return ImGuiHelpers::buttonIconicSvg(
        exceptions.noChecks() ? SI::UI::cAttachmentChecksOffIcon : SI::UI::cAttachmentChecksIcon, { size, size }, id,
        { size, size },
        { .tooltip = tooltip.c_str(),
          .iconColor = SI::UI::styleColor( buttonStyle, HelpersUI::Style::iconColorKey ) } );
}

int appliedCheckCount( const DataModel::AttachmentCheckExceptions& exceptions )
{
    if ( exceptions.noChecks() )
        return 0;
    return int( std::ranges::count_if(
        DataModel::cAttachmentChecks,
        [&exceptions]( const DataModel::AttachmentCheck check ) { return !exceptions.isSwitchedOff( check ); } ) );
}

bool drawChecksIconWithCount( const DataModel::AttachmentCheckExceptions& exceptions, const float size )
{
    const MR::Color tint = SI::UI::styleColor( sChecksButtonStyle( exceptions ), HelpersUI::Style::iconColorKey );
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const auto image = ImGuiHelpers::loadIconSVG(
        exceptions.noChecks() ? SI::UI::cAttachmentChecksOffIcon : SI::UI::cAttachmentChecksIcon, { size, size },
        tint );
    if ( image )
        ImGui::Image( *image, { size, size } );
    else
        ImGui::Dummy( { size, size } );
    ImGui::SameLine( 0.f, ImGui::GetStyle().ItemInnerSpacing.x );
    ImGui::TextUnformatted( std::to_string( appliedCheckCount( exceptions ) ).c_str() );
    // asked of the mouse: a picture and a text are no items ImGui hovers under a selectable row
    return ImGui::IsMouseHoveringRect( corner, ImGui::GetItemRectMax() );
}

bool beginChecksWindow(
    const char* popupId, const std::string& title, const char* explanation, const std::string& subtitle )
{
    if ( !ImGui::BeginPopup( popupId ) )
        return false;

    ImGui::TextUnformatted( title.c_str() );
    ImGui::SameLine();
    SI::UI::infoImageWithTooltip( explanation );

    // read after SameLine: past an item the cursor already stands on the next line, at the left edge
    ImGui::SameLine();
    const float closeButtonWidth = MR::StyleConsts::Modal::exitBtnSize * MR::UI::scale();
    ImGui::SetCursorPosX( std::max( ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - closeButtonWidth ) );
    ImGui::ModalExitButton();

    SI::UI::hintText( subtitle );
    SI::UI::separator( true );
    return true;
}

void endChecksWindow()
{
    ImGui::EndPopup();
}

} // namespace AttachmentChecksUI
