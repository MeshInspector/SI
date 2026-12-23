#include "AttachmentChecksUI.h"

#include "SIUIElements.h"
#include "UIUtils.h"

#include "DataModelUtils/AttachmentsCorrectness.h"

namespace AttachmentChecksUI
{

std::string checkLabel( const DataModel::AttachmentCheck check )
{
    switch ( check )
    {
    case DataModel::AttachmentCheck::ToothContact:
        return s_tr( "Contact with the tooth" );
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
        return s_tr( "An attachment that does not touch its tooth, or is sunk into it." );
    case DataModel::AttachmentCheck::StageRange:
        return s_tr( "An availability range that puts the attachment on no stage." );
    case DataModel::AttachmentCheck::OppositeJawTeeth:
        return s_tr( "An attachment that intersects a tooth of the opposite jaw." );
    case DataModel::AttachmentCheck::OtherAttachments:
        return s_tr( "Two attachments that intersect each other." );
    case DataModel::AttachmentCheck::GingivaCollision:
        return s_tr( "An attachment that intersects the gingiva. Checking it is noticeably slower." );
    case DataModel::AttachmentCheck::CloseToGum:
        return s_tr( "An attachment closer to the gingiva than the distance below." );
    case DataModel::AttachmentCheck::CloseToNeighbor:
        return s_tr( "An attachment closer than the distance below to a neighboring tooth or to its attachments." );
    }
    MLHelpers::fatalError( "Attachments: a check without its tooltip" );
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
        bool takesPart = !exceptions.isSwitchedOff( check );
        if ( SI::UI::checkbox( checkLabel( check ).c_str(), &takesPart ) )
        {
            exceptions.setSwitchedOff( check, !takesPart );
            changed = true;
        }
        if ( !settings.isOn( check ) )
            ImGuiHelpers::setEnabledTooltipIfHovered(
                _tr( "Switched off in the Checks tab: it runs for no attachment until it is switched on there." ) );
    }
    ImGui::EndDisabled();
    return changed;
}

} // namespace AttachmentChecksUI
