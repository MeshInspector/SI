#include "ExportApproval.h"

#include "i18n.h"
#include "PermissionsUtils.h"

#include "DataModel/JawPair.h"

#include <optional>

namespace ExportApproval
{

Decision decide( bool featureOn, DataModel::RevisionStatus status, bool hasUnlockPermission )
{
    if ( !featureOn )
        return { true, Cause::FeatureOff };
    if ( status == DataModel::RevisionStatus::Approved )
        return { true, Cause::Approved };
    if ( hasUnlockPermission )
        return { true, Cause::UnlockPermission };
    return { false, Cause::NotApproved };
}

namespace
{
std::pair<Decision, DataModel::RevisionStatus> sCurrentDecision()
{
    const bool featureOn = MLHelpers::getConfig<bool, "clinical.Export.RequireApprovedSetup">();
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto status = jawPair ? jawPair->getRevisionStatus() : DataModel::RevisionStatus::None;
    const bool hasUnlock = Permissions::isPermissionAvailable( "cms_cases_unlock" );
    return { decide( featureOn, status, hasUnlock ), status };
}

std::string sDecisionText( const Decision& decision, DataModel::RevisionStatus status )
{
    switch ( decision.cause )
    {
    case Cause::FeatureOff:
        return "allowed (feature off)";
    case Cause::Approved:
        return "allowed (setup approved)";
    case Cause::UnlockPermission:
        return "allowed (unapproved setup, cms_cases_unlock)";
    case Cause::NotApproved:
        return std::string( "blocked (setup not approved, revision status " ) +
            std::string( magic_enum::enum_name( status ) ) + ")";
    default:
        MLHelpers::fatalError( "unexpected ExportApproval::Cause" );
    }
}
} // namespace

std::string getDisableReason()
{
    static std::optional<Decision> lastDecision;

    const auto [decision, status] = sCurrentDecision();

    if ( !lastDecision || *lastDecision != decision )
    {
        lastDecision = decision;
        Logs::info( "Export approval check: {}", sDecisionText( decision, status ) );
    }

    return decision.allowed ? std::string{} : s_tr( "Export is not allowed: the setup is not approved." );
}

std::string getUnapprovedWarning()
{
    return s_tr( "The setup is not approved. Export is allowed by your permission." );
}

bool onExportEntered( std::string_view exportName )
{
    const auto [decision, status] = sCurrentDecision();

    Logs::info( "Export approval on entering {}: {}", exportName, sDecisionText( decision, status ) );

    return decision.cause == Cause::UnlockPermission;
}

} // namespace ExportApproval
