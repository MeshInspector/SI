#pragma once
#include "exports.h"

#include "DataModel/ToothId.h"

#include "MRMesh/MRViewportId.h"

namespace DataModel
{
class JawPair;
} // namespace DataModel

namespace Visibility
{
BASICUTILS_API void setJawVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setJawsVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setOriginalScanVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setOriginalScansVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setJawScanVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setJawScansVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setGingivaScanVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setGingivaScansVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setGingivaVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setGingivasVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
// Hands the visibility of the jaw's gingivas to the one of its model and hides the others, once that one exists.
BASICUTILS_API void showGingivaOfJawType( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );
BASICUTILS_API void setCrownsTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setCrownsTreesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setTeethTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setTeethTreesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setPonticsTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setPonticsTreesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setCTTeethTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setCTTeethTreesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setVeneerUnitsTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setVeneerUnitsTreesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setFillersTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
// The attachments switch, one per jaw pair: an attachment shows when it is on and the attachment stands on the stage.
BASICUTILS_API void setAttachmentsVisible( const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair );
BASICUTILS_API void setFillersTreesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setPrintableModelVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setPrintableModelsVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setPrintableMatrixVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setPrintableMatricesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setAlignerVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setAlignersVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setCrownVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setToothVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setArchVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setArchesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setVeneerVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setNightguardVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setVeneersVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setNightguardsVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setVeneerMinimumThicknessVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setVeneerMinimumThicknessesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setSkullBoneVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setSkullBonesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );
BASICUTILS_API void setCBCTVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );

[[nodiscard]] BASICUTILS_API bool isJawVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isOriginalScanVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isJawScanVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isGingivaScanVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isGingivaVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isCrownsTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isTeethTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isPonticsTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isCTTeethTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isCrownVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isToothVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isArchVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isVeneerVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );

[[nodiscard]] BASICUTILS_API bool isNightguardVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );

[[nodiscard]] BASICUTILS_API bool isVeneerMinimumThicknessVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );

[[nodiscard]] BASICUTILS_API bool isVeneerUnitsTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::all() );

[[nodiscard]] BASICUTILS_API bool isFillersTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

// The attachments switch of jawPair; a pair not switched yet shows them.
[[nodiscard]] BASICUTILS_API bool areAttachmentsVisible( const std::shared_ptr<DataModel::JawPair>& jawPair );
// The switch is on and a tooth presented on stageIdx has an attachment.
[[nodiscard]] BASICUTILS_API bool isAnyAttachmentVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int stageIdx );

[[nodiscard]] BASICUTILS_API bool isPrintableModelVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isPrintableMatrixVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isAlignerVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isSkullBoneVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask = MR::ViewportMask::any() );

[[nodiscard]] BASICUTILS_API bool isCBCTVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, MR::ViewportMask viewportMask = MR::ViewportMask::any() );

// Toggles the visibility of upper and lower jaws when exactly one of them is visible in the given viewport.
BASICUTILS_API bool toggleJawVisibility(
    const std::shared_ptr<DataModel::JawPair>& jawPair, MR::ViewportMask viewportMask = MR::ViewportMask::any() );

BASICUTILS_API void hideAll(
    const std::shared_ptr<DataModel::JawPair>& jawPair, MR::ViewportMask viewportMask = MR::ViewportMask::all() );

// A tooth or a pontic shows if it is presented on stageIndex; what follows the stages keeps it so from there.
BASICUTILS_API void setTeethVisibleByPresence(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int stageIndex );

// The viewports the Show/Hide buttons act on: the current one or all, as manageVisibilityOnlyInCurrentViewport says
BASICUTILS_API MR::ViewportMask managedViewports();

// Shows the parents of a tooth or a pontic, and the tooth itself only if it is presented on stageIndex
BASICUTILS_API void showToothWithParents(
    const std::shared_ptr<DataModel::JawPair>& jawPair, DataModel::Tooth& tooth, const int stageIndex,
    MR::ViewportMask viewportMask );

// What shows when a case opens: the teeth with the pontics, the gingiva and the attachments, else the crowns with the
// gingiva scans, else the jaw scans; stageIndex is the active stage, the one the teeth are shown for.
BASICUTILS_API void setupOnCaseOpened( const std::shared_ptr<DataModel::JawPair>& jawPair, const int stageIndex );
} // namespace Visibility
