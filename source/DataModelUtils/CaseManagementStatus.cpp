#include "CaseManagementStatus.h"

#include "CaseManagement.h"
#include "i18n.h"
#include "MainThread.h"
#include "WebServices/CMSCommunication.h"
#include "WebServices/WebAuthorization.h"

namespace
{

// lock not taken by whoever completes stays
void sUnlockCompletedCase( const std::string& cloudId, const bool unlock )
{
    if ( !unlock )
        return;
    if ( const auto r = WebServices::unlockCase( cloudId ); !r )
        Logs::warn( "Case completion: unlockCase failed for {}: {}.", cloudId, r.error() );
}

// Worker: saves case to CMS, sets it @p status there and, with @p unlock, unlocks it, whatever came of first two.
// Errors are logged here in English and returned translated
MR::Expected<void> sSaveCaseWithStatusSync(
    const std::string& cloudId, const CaseManagement::CaseStatus status, const bool unlock,
    const CaseManagement::SaveCaseParams& params )
{
    if ( const auto saved = CaseManagement::saveCaseSync( params ); !saved )
    {
        // A failed upload leaves the CMS record IN_PROGRESS (no rollback), like the import flow; the error of
        // saveCaseSync is translated already, so it is not logged here
        Logs::error( "Case completion: saving case {} to CMS failed.", cloudId );
        sUnlockCompletedCase( cloudId, unlock );
        return MR::unexpected( fmt::format( f_tr( "The case could not be saved to the CMS: {}" ), saved.error() ) );
    }
    const std::string statusName = CaseManagement::getCaseStatusAsString( status );
    if ( const auto r = WebServices::setCaseStatus( cloudId, statusName ); !r )
    {
        Logs::error( "Case completion: setCaseStatus {} failed for {}: {}.", statusName, cloudId, r.error() );
        sUnlockCompletedCase( cloudId, unlock );
        return MR::unexpected(
            fmt::format(
                f_tr( "The case could not be set {} in the CMS: {}" ), statusName, translateError( r.error() ) ) );
    }
    sUnlockCompletedCase( cloudId, unlock );
    Logs::info( "Case completion: case {} saved to CMS, set {}{}.", cloudId, statusName, unlock ? ", unlocked" : "" );
    return {};
}

} // namespace

namespace CaseManagement
{

MR::Expected<bool> lockCaseSync( const std::string& cloudId )
{
    const auto lockResult = WebServices::lockCase( cloudId );
    if ( !lockResult )
        return MR::unexpected( lockResult.error() );
    return !lockResult->isAlreadyLockedByCurrentUser;
}

bool isLockedByThisAccount( const WebServices::CaseDataResult& caseInfo )
{
    return caseInfo.isLocked &&
        caseInfo.lockedByUid == WebServices::WebAuthorization::instance().getCredentials().permissions.userUid;
}

std::string getCaseStatusAsString( const CaseStatus caseStatus )
{
    switch ( caseStatus )
    {
    case CaseStatus::NEW:
        return "NEW";
    case CaseStatus::IN_PROGRESS:
        return "IN_PROGRESS";
    case CaseStatus::DONE:
        return "DONE";
    default:
        return "UNKNOWN";
    };
}

CaseStatus getCaseStatusByString( const std::string& caseStatus )
{
    if ( caseStatus == "NEW" )
        return CaseStatus::NEW;
    if ( caseStatus == "IN_PROGRESS" )
        return CaseStatus::IN_PROGRESS;
    if ( caseStatus == "DONE" )
        return CaseStatus::DONE;
    return CaseStatus::UNKNOWN;
}

bool isNewCase( const std::optional<std::string>& status )
{
    return !status || getCaseStatusByString( *status ) == CaseStatus::NEW;
}

std::string getCaseStatusApprovalAsString( const CaseStatusApproval caseStatusApproval )
{
    switch ( caseStatusApproval )
    {
    case CaseStatusApproval::NONE:
        return "";
    case CaseStatusApproval::APPROVED:
        return "APPROVED";
    default:
        return "";
    };
}

CaseStatusApproval getCaseStatusApprovalByString( const std::string& caseStatusApproval )
{
    if ( caseStatusApproval == "APPROVED" )
        return CaseStatusApproval::APPROVED;
    return CaseStatusApproval::NONE;
}

MR::Expected<void> completeCaseInCmsSync(
    const std::optional<Utils::CaseType> billedAs, const CaseStatus status, const bool unlock,
    const bool updatePermissions )
{
    bool opened = false;
    std::string cloudId;
    SaveCaseParams params;
    Threading::MainThread::runAndWait(
        [&opened, &cloudId, &params]()
        {
            opened = DataModel::isCaseOpened();
            if ( opened )
                cloudId = DataModel::Case::instance().getCloudCMSId();
            params.saveViewerPreviewFile = isSaveViewerPreviewFileEveryCaseSaving();
        } );
    if ( !opened )
    {
        Logs::error( "Case completion: no case is open." );
        return MR::unexpected( s_tr( "There is no open case to complete." ) );
    }
    if ( cloudId.empty() )
    {
        Logs::error( "Case completion: the case has no CMS code; create it in the CMS first." );
        return MR::unexpected( s_tr( CASE_CMS_CODE_NOT_SET ) );
    }

    if ( !billedAs )
        Logs::info( "Case completion: case {} is saved without an export charge.", cloudId );
    else if (
        const auto charged =
            WebServices::chargeCaseExportSync( cloudId, { Utils::getStringByCaseTypeUpper( *billedAs ) } );
        !charged )
    {
        // The case is left untouched and still locked, so the completion can be retried as is
        Logs::error( "Case completion: export charge failed: {}.", charged.error() );
        return MR::unexpected(
            fmt::format( f_tr( "The export could not be charged: {}" ), translateError( charged.error() ) ) );
    }
    if ( updatePermissions )
        WebServices::WebAuthorization::instance().updatePermissionsSync();

    if ( auto saved = sSaveCaseWithStatusSync( cloudId, status, unlock, params ); !saved )
        return saved;

    // what the case keeps about it changes on the main thread, as saveCaseWithProgress does it
    Threading::MainThread::runAndWait(
        [status]()
        {
            auto& theCase = DataModel::Case::instance();
            theCase.setLastSavedTime( std::chrono::system_clock::now() );
            theCase.setCaseStatus( getCaseStatusAsString( status ) );
            DataModel::signal()( Event::Type::CaseSaved );
        } );
    return {};
}

} // namespace CaseManagement
