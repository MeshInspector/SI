#include "CaseManagementStatus.h"

#include "CaseManagement.h"
#include "i18n.h"
#include "MainThread.h"
#include "WebServices/CMSCommunication.h"
#include "WebServices/WebAuthorization.h"

namespace
{

void sUnlockCompletedCase( const std::string& cloudId )
{
    if ( const auto r = WebServices::unlockCase( cloudId ); !r )
        Logs::warn( "Case completion: unlockCase failed for {}: {}.", cloudId, r.error() );
}

// A worker: saves the case to the CMS, sets it DONE there and unlocks it, whatever came of the first two.
// Errors are logged here in English and returned translated
MR::Expected<void> sSaveCaseAsDoneSync( const std::string& cloudId, const CaseManagement::SaveCaseParams& params )
{
    if ( const auto saved = CaseManagement::saveCaseSync( params ); !saved )
    {
        // A failed upload leaves the CMS record IN_PROGRESS (no rollback), like the import flow; the error of
        // saveCaseSync is translated already, so it is not logged here
        Logs::error( "Case completion: saving case {} to CMS failed.", cloudId );
        sUnlockCompletedCase( cloudId );
        return MR::unexpected( fmt::format( f_tr( "The case could not be saved to the CMS: {}" ), saved.error() ) );
    }
    const std::string done = CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::DONE );
    if ( const auto r = WebServices::setCaseStatus( cloudId, done ); !r )
    {
        Logs::error( "Case completion: setCaseStatus DONE failed for {}: {}.", cloudId, r.error() );
        sUnlockCompletedCase( cloudId );
        return MR::unexpected(
            fmt::format( f_tr( "The case could not be set DONE in the CMS: {}" ), translateError( r.error() ) ) );
    }
    sUnlockCompletedCase( cloudId );
    Logs::info( "Case completion: case {} saved to CMS, set DONE, unlocked.", cloudId );
    return {};
}

} // namespace

namespace CaseManagement
{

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
    const std::optional<Utils::CaseType> billedAs, const bool updatePermissions,
    const Threading::MainThread& mainThread )
{
    bool opened = false;
    std::string cloudId;
    SaveCaseParams params;
    mainThread.runAndWait(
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

    if ( auto done = sSaveCaseAsDoneSync( cloudId, params ); !done )
        return done;

    // what the case keeps about it changes on the main thread, as saveCaseWithProgress does it
    mainThread.runAndWait(
        []()
        {
            auto& theCase = DataModel::Case::instance();
            theCase.setLastSavedTime( std::chrono::system_clock::now() );
            theCase.setCaseStatus( getCaseStatusAsString( CaseStatus::DONE ) );
            DataModel::signal()( Event::Type::CaseSaved );
        } );
    return {};
}

} // namespace CaseManagement
