#include "CaseManagement.h"

#include "Application.h"
#include "WebServices/WebAuthorization.h"
#include "WebServices/WebSettings.h"

namespace CaseManagement
{

bool isUseCaseManagementServiceCloud()
{
    if ( !WebServices::isWebAuthorizationEnabled() )
        return false;

    return MLHelpers::getConfig<bool, "technical.WebServices.UseCaseManagementServiceCloud">();
}

bool isUseCaseStandaloneLocal()
{
    return MLHelpers::getConfig<bool, "technical.WebServices.UseCaseStandaloneLocal">();
}

bool isSaveViewerPreviewFileEveryCaseSaving()
{
    return MLHelpers::getConfig<bool, "technical.Plugins.Save.SaveViewerPreviewFileEveryCaseSaving">();
}

bool isCaseHasUnsavedChanges()
{
    if ( !DataModel::isCaseOpened() || DataModel::isCaseLocked() || Application::isDoctorViewer() )
        return false;
    // todo: a criterion - the history of the scene changed since the case was opened or saved, or a change made past it
    return true;
}

std::string casePortalUrl()
{
    return casePortalUrl( DataModel::isCaseOpenedFromCMS() ? DataModel::Case::instance().getCloudCMSId() : "" );
}

std::string casePortalUrl( const std::string& caseCode )
{
    // config gives root of portal, with or without its last slash
    std::string url = WebServices::getEnvironment().webCaseManagementServicePortalUrl;
    if ( !url.empty() && url.back() != '/' )
        url += '/';
    url += "cases";
    if ( !caseCode.empty() )
        url += "/" + caseCode;
    return url;
}

const char* casePortalTooltip()
{
    return DataModel::isCaseOpenedFromCMS() ? TOOLTIP_OPEN_CASE_ON_CMS_PORTAL : TOOLTIP_OPEN_CASES_CMS_PORTAL;
}

} // namespace CaseManagement
