#pragma once
#include "exports.h"

namespace MR
{
class ObjectMesh;
}

namespace CaseExport
{

struct PrintingMeshHealersEnablement
{
    bool components = false;
    bool holes = false;
    bool disorientation = false;
    bool smallTunnes = false;
    bool selfies = false;
    bool degeneracies = false;

    bool operator==( const PrintingMeshHealersEnablement& other ) const = default;

    MLHELPERS_REFLECTED(("Components",components)("Holes",holes)("Disorientation",disorientation)("SmallTunnes",smallTunnes)("Selfies",selfies)("Degeneracies",degeneracies))
};

SMILEINSPECTORPLUGINS_API const PrintingMeshHealersEnablement& getDefaultPrintingMeshHealersEnablement();

SMILEINSPECTORPLUGINS_API int getProgressStepsCount( const PrintingMeshHealersEnablement& setup );
// returns number of found issues
SMILEINSPECTORPLUGINS_API int healMeshForPrinting(
    const std::shared_ptr<MR::ObjectMesh>& originalObjectMesh, const PrintingMeshHealersEnablement& setup );

} // namespace CaseExport
