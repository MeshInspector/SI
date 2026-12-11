#pragma once
#include "exports.h"

#include "MRMesh/MRViewportId.h"

namespace ManualAlignViewports
{

using namespace MR;

struct FFPViewportsIds
{
    ViewportId floatingId;
    ViewportId fixedId;
    ViewportId previewId;
};

// set 3 viewports mode:
// left top - floating
// left bottom - fixed
// right preview
SMILEINSPECTORPLUGINS_API FFPViewportsIds setupFixedFloatingPreviewViewports();
SMILEINSPECTORPLUGINS_API void restoreSingleViewport();

using VisibilityBackup = std::vector<std::pair<std::shared_ptr<VisualObject>, ViewportMask>>;

// prepares map to backup and then restore visibility masks of objects in scene
SMILEINSPECTORPLUGINS_API VisibilityBackup prepareVisibilityBackup();
SMILEINSPECTORPLUGINS_API void restoreVisibilityBackup( VisibilityBackup&& backup );

} // namespace ManualAlignViewports
