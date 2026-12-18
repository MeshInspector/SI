#pragma once
#include "exports.h"

#include <string>
#include <unordered_set>

namespace DataModel
{

DATAMODELUTILS_API MR::Expected<void> checkCrownsForGeneratingVeneers(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

DATAMODELUTILS_API MR::Expected<void> checkTeethForGeneratingVeneers(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

DATAMODELUTILS_API MR::Expected<void> checkCMSAvailable();

// The checks a case is asked about before an action is offered. The error is user-facing text: the
// UI shows it as the reason the action is unavailable. They live here rather than in DataModel so
// that the model itself says nothing in the user's language.
DATAMODELUTILS_API MR::Expected<void> checkCaseOpened();
DATAMODELUTILS_API MR::Expected<void> checkCaseOpenedFromCMS();
DATAMODELUTILS_API MR::Expected<void> checkCaseEditable();
DATAMODELUTILS_API MR::Expected<void> checkCaseOpenedAndEditable();
DATAMODELUTILS_API MR::Expected<void> checkRevisionEditable( const std::shared_ptr<JawPair>& jawPair );
DATAMODELUTILS_API MR::Expected<void> checkRevisionCanBeUnlocked( const std::shared_ptr<JawPair>& jawPair );
DATAMODELUTILS_API MR::Expected<void> checkScansFacialOcclusalAdjusted();
DATAMODELUTILS_API MR::Expected<void> checkScansFacialOcclusalAdjusted( const std::shared_ptr<JawPair>& jawPair );
DATAMODELUTILS_API MR::Expected<void> checkJawPairsExists();
DATAMODELUTILS_API MR::Expected<void> checkJawExists( const std::shared_ptr<JawPair>& jawPair, JawType jawType );
// Upper and lower alike: what works on the bite between them has nothing to do with one jaw
DATAMODELUTILS_API MR::Expected<void> checkBothJawsExist( const std::shared_ptr<JawPair>& jawPair );
// Teeth on the upper and on the lower jaw, each: teeth on one of them is not enough
DATAMODELUTILS_API MR::Expected<void> checkBothJawsTeethExist( const std::shared_ptr<JawPair>& jawPair );
DATAMODELUTILS_API MR::Expected<void> checkOriginalScanExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODELUTILS_API MR::Expected<void> checkJawScanExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkGingivaScanExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkGingivaExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkCrownsExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkCrownsNoExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkTeethExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkPonticsExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkCTTeethExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkTeethNoExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
// Nothing has been made of the scans yet - neither crowns nor teeth - so the scan meshes may still be changed
DATAMODELUTILS_API MR::Expected<void> checkScansNotSegmented(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkArchExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkNightguardExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkVeneerExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkVeneerMinimumThicknessExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkVeneerUnitsExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkSkullBoneExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkCBCTScanExists( const std::shared_ptr<JawPair>& jawPair );
DATAMODELUTILS_API MR::Expected<void> checkFillersExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown, const int fromStageIndex = -1,
    const int toStageIndex = -1 );
DATAMODELUTILS_API MR::Expected<void> checkAttachmentsExists(
    const std::shared_ptr<JawPair>& jawPair, const int stageIdx );
DATAMODELUTILS_API MR::Expected<void> checkAlignerExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown, const int fromStageIndex = -1,
    const int toStageIndex = -1 );
DATAMODELUTILS_API MR::Expected<void> checkPrintableModelExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown, const int fromStageIndex = -1,
    const int toStageIndex = -1 );
DATAMODELUTILS_API MR::Expected<void> checkPrintableMatrixExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown, const int fromStageIndex = -1,
    const int toStageIndex = -1 );
DATAMODELUTILS_API MR::Expected<void> checkCaseReadyToExportToViewer();
DATAMODELUTILS_API MR::Expected<void> checkRevisonReadyToExportToViewer( const std::shared_ptr<JawPair>& jawPair );

// Which of the requested revisions may go into a viewer preview; an empty request means all of them.
// An error when none qualifies, with the reason the user is shown.
DATAMODELUTILS_API MR::Expected<std::unordered_set<std::string>> revisionsForViewerPreview(
    const std::unordered_set<std::string>& requested = {} );
DATAMODELUTILS_API bool isRevisionLocked( const std::shared_ptr<JawPair>& jawPair );
DATAMODELUTILS_API bool isRevisionCanBeUnlocked( const std::shared_ptr<JawPair>& jawPair );

} // namespace DataModel
