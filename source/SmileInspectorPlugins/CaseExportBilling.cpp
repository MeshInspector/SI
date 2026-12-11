#include "CaseExportBilling.h"

#include "SmileInspectorCommonPlugins/UIShowModal.h"

#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"

#include "DataModel/Case.h"
#include "DataModel/DataModelUtils.h"

namespace
{

// Touched from the UI thread only: both chargeThenExport and the charge callback run there.
bool sChargeInProgress = false;

} // namespace

namespace CaseExportBilling
{

void chargeThenExport( Utils::CaseType caseType, std::function<void()> onCharged )
{
    if ( !onCharged )
        return;

    if ( !DataModel::isCaseOpenedFromCMS() )
    {
        onCharged();
        return;
    }

    // Callers keep the Export button disabled while the charge is in flight; this only backs that up.
    if ( sChargeInProgress )
    {
        Logs::warn( "Export charge is already in progress, the repeated export request is ignored" );
        return;
    }
    sChargeInProgress = true;

    Logs::info( "Charging the export of case {} before starting it", DataModel::Case::instance().getCloudCMSId() );
    WebServices::chargeCaseExportAsync(
        DataModel::Case::instance().getCloudCMSId(), { Utils::getStringByCaseTypeUpper( caseType ) },
        [onCharged]( MR::Expected<void> res )
        {
            sChargeInProgress = false;
            if ( !res )
            {
                HelpersUI::ImGuiShowModalDialog(
                    HelpersUI::ModalDialogType::Error, s_tr( "Export error" ),
                    s_tr( "The export was not started." ) + "\n" + res.error() );
                return;
            }
            onCharged();
        } );
}

bool isChargeInProgress()
{
    return sChargeInProgress;
}

std::string chargeInProgressReason()
{
    return s_tr( "Charging the export, please wait." );
}

} // namespace CaseExportBilling
