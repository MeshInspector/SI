#pragma once
#include "exports.h"

#include "Utils/CaseType.h"

#include <functional>

namespace CaseExportBilling
{

// Charges the export of the active case and runs onCharged only on success, showing an error dialog otherwise
SMILEINSPECTORPLUGINS_API void chargeThenExport( Utils::CaseType caseType, std::function<void()> onCharged );

// True while a charge request is in flight; the Export button must stay disabled until it completes
SMILEINSPECTORPLUGINS_API bool isChargeInProgress();

// Reason to show on the Export button disabled by isChargeInProgress()
SMILEINSPECTORPLUGINS_API std::string chargeInProgressReason();

} // namespace CaseExportBilling
