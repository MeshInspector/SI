#pragma once
#include "exports.h"

#include "CaseManagementCreateCase.h"
#include "CaseManagementFiles.h"
#include "CaseManagementOpenCase.h"
#include "CaseManagementOpenRequest.h"
#include "CaseManagementRevisions.h"
#include "CaseManagementSaveCase.h"
#include "CaseManagementScans.h"
#include "CaseManagementStatus.h"

#include <string>

// What the application's settings say about where cases live. The rest of CaseManagement - creating, opening and
// saving a case, its files, revisions, scans and statuses, the request an application was started with - has
// headers of its own, all included here
namespace CaseManagement
{

DATAMODELUTILS_API bool isUseCaseManagementServiceCloud();
DATAMODELUTILS_API bool isUseCaseStandaloneLocal();
DATAMODELUTILS_API bool isSaveViewerPreviewFileEveryCaseSaving();
// Whether closing the open case loses work, and the user is to be asked first. There is no criterion yet: any open
// case the user may save counts, as it always did on close
DATAMODELUTILS_API bool isCaseHasUnsavedChanges();

// The Case Management Service portal, at the open case when it came from there.
DATAMODELUTILS_API std::string casePortalUrl();
// Cases page of the portal, at @p caseCode when it is given
DATAMODELUTILS_API std::string casePortalUrl( const std::string& caseCode );
// What a button opening casePortalUrl() says; an untranslated msgid.
DATAMODELUTILS_API const char* casePortalTooltip();

} // namespace CaseManagement
