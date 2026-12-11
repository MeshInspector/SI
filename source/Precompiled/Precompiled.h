#pragma once

// CMake force-includes this header into every source, an Objective-C++ one (.mm) too; there it stays out: such a file
// talks to the OS only, and Foundation's macros (YES, NO, nil) do not mix with our headers
#ifndef __OBJC__

#if defined( _MSC_VER )
#include "MRPch/MREigen.h"
#else
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wall"
#include "MRPch/MREigen.h"
#pragma clang diagnostic pop
#endif

#include "MRMesh/MRAffineXf.h"
#include "MRMesh/MRChangeObjectAction.h"
#include "MRMesh/MRLine3.h"
#include "MRMesh/MRLineSegm.h"
#include "MRMesh/MRMatrix3.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRPlane3.h"
#include "MRMesh/MRStringConvert.h"
#include "MRMesh/MRVector3.h"

#include "MRViewer/ImGuiHelpers.h"
#include "MRViewer/MRHistoryStore.h"
#include "MRViewer/MRImGuiMultiViewport.h"
#include "MRViewer/MRMouseController.h"
#include "MRViewer/MRPointInAllSpaces.h"
#include "MRViewer/MRUIStyle.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewerEventsListener.h"
#include "MRViewer/MRViewport.h"

#include "imgui_internal.h"

#include "DataModelUtils/i18n.h"

#include "DataModel/Case.h"
#include "DataModel/Crown.h"
#include "DataModel/Crowns.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/DentalBitset.h"
#include "DataModel/DentalContainer.h"
#include "DataModel/DentalMeshObject.h"
#include "DataModel/Event.h"
#include "DataModel/Gingiva.h"
#include "DataModel/GingivaScan.h"
#include "DataModel/GlobalCoordinateSystem.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawScan.h"
#include "DataModel/StageController.h"
#include "DataModel/Teeth.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothId.h"
#include "DataModel/ToothLandmarksModel.h"
#include "DataModel/ToothLandmarkTypes.h"
#include "DataModel/ToothType.h"

#include "Geometry/AngleUtils.h"
#include "Geometry/LengthUtils.h"
#include "Geometry/XfUtils.h"

#include "Settings/global_config.h"
#include "Utils/Dictionary.h"
#include "Utils/Logs.h"
#include "Utils/PathUtils.h"
#include "Utils/PlatformDepended.h"
#include "Utils/SystemUtils.h"

#include <map>
#include <numeric>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#endif // __OBJC__
