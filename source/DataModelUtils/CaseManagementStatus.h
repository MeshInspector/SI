#pragma once
#include "exports.h"

#include "MainThread.h"

#include "Utils/CaseType.h"

#include <functional>
#include <optional>
#include <string>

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

DATAMODELUTILS_API std::string getCaseStatusAsString( const CaseStatus caseStatus );
DATAMODELUTILS_API CaseStatus getCaseStatusByString( const std::string& caseStatus );
DATAMODELUTILS_API std::string getCaseStatusApprovalAsString( const CaseStatusApproval caseStatus );
DATAMODELUTILS_API CaseStatusApproval getCaseStatusApprovalByString( const std::string& caseStatus );
// A worker: hands the opened CMS case back as finished, as an unattended service ends its work - charges the export
// billed as @p billedAs (no charge without it), saves the case to the CMS, sets it DONE and unlocks it; a failed charge
// keeps it locked for a retry. The network is waited for on the worker; the case is read and told it was saved only
// through @p mainThread, so a console passes a MainThread of its own instead of the viewer's command loop.
// @p updatePermissions asks the permissions again after the charge, which may take one away - for whoever goes on
// working, not a console that exits
DATAMODELUTILS_API MR::Expected<void> completeCaseInCmsSync(
    const std::optional<Utils::CaseType> billedAs, const bool updatePermissions,
    const Threading::MainThread& mainThread );

} // namespace CaseManagement
