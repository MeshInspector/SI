#pragma once
#include "exports.h"

#include "Utils/CaseType.h"

#include <functional>
#include <optional>
#include <string>

namespace WebServices
{
struct CaseDataResult;
} // namespace WebServices

namespace CaseManagement
{

enum class CaseStatus
{
    NEW,
    IN_PROGRESS,
    DONE,
    UNKNOWN,
};

enum class CaseStatusApproval
{
    NONE,
    APPROVED,
};

// Worker: locks case of CMS. True - lock is taken here, and whoever took it gives it back; false - this account held
// it already, so it stays when work is over
DATAMODELUTILS_API MR::Expected<bool> lockCaseSync( const std::string& cloudId );
// By card of case: lock is held by account signed in
DATAMODELUTILS_API bool isLockedByThisAccount( const WebServices::CaseDataResult& caseInfo );

DATAMODELUTILS_API std::string getCaseStatusAsString( const CaseStatus caseStatus );
DATAMODELUTILS_API CaseStatus getCaseStatusByString( const std::string& caseStatus );
// Status of case card: NEW, or none - never saved in CMS, its case is made of its scans
DATAMODELUTILS_API bool isNewCase( const std::optional<std::string>& status );
DATAMODELUTILS_API std::string getCaseStatusApprovalAsString( const CaseStatusApproval caseStatus );
DATAMODELUTILS_API CaseStatusApproval getCaseStatusApprovalByString( const std::string& caseStatus );
// Worker: hands opened CMS case back - charges export billed as @p billedAs (none without it), saves case to CMS,
// sets it @p status, with @p unlock unlocks it; failed charge keeps it locked for retry. Case is read on main
// thread.
// @p updatePermissions asks permissions again after charge - for whoever goes on working, not console that exits
DATAMODELUTILS_API MR::Expected<void> completeCaseInCmsSync(
    const std::optional<Utils::CaseType> billedAs, const CaseStatus status, const bool unlock,
    const bool updatePermissions );

} // namespace CaseManagement
