#pragma once
#include "../exports.h"

#include "TerminalToothCap.h"

#include "DataModel/DentalContainer.h"
#include "DataModel/JawType.h"
#include "DataModel/RealGingivaTrimline.h"
#include "DataModel/ToothId.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMesh.h"

class IArchForm;

namespace DataModel
{
class JawPair;
} // namespace DataModel

namespace RealGingiva
{

using DataModel::InitialTrimlineParams;

// The cutting line and what it was read off by, all indexed on the gingiva scan's own topology.
struct InitialTrimline
{
    DentalContainer<MR::VertBitSet> marginVerts; // the hole each crown's region cut out of the scan
    std::vector<MR::VertId> keyVerts; // the closed line in loop order; empty when the scan offers none
    MR::VertBitSet forbiddenVerts; // the scan's islands, which carry no line
    std::vector<TerminalCap> terminalCaps; // one per terminal tooth the treatment reached
    InitialTrimlineParams params; // the ones it was laid out with
};

// The margin of a tooth in the scan's coordinates; empty when the tooth has none.
using ToothMarginGetter = std::function<MR::Contour3f( ToothID )>;

// The automatic cutting line on the gingiva scan; the jaw scan tells its holes apart, the arch orders the teeth.
DENTALGEOMETRY_API MR::Expected<InitialTrimline> buildInitialTrimline(
    const MR::Mesh& gingivaScanMesh, const MR::Mesh& jawScanMesh,
    const DentalContainer<MR::FaceBitSet>& toothAreasOnScan, const IArchForm* arch,
    const ToothMarginGetter& terminalToothMargin, const InitialTrimlineParams& params );

// What the line of a jaw is laid out from, taken off the case on the main thread: a worker reads none of the scene.
struct TrimlineSources
{
    std::shared_ptr<const MR::Mesh> gingivaScanMesh;
    std::shared_ptr<const MR::Mesh> jawScanMesh;
    DentalContainer<MR::FaceBitSet> toothAreasOnScan;
    std::shared_ptr<IArchForm> archForm;
    DentalContainer<MR::Contour3f> zeroStageToothMargins; // in the scans' frame, where the zero stage puts the teeth
};
DENTALGEOMETRY_API MR::Expected<TrimlineSources> collectTrimlineSources(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );
DENTALGEOMETRY_API MR::Expected<InitialTrimline> buildInitialTrimline(
    const TrimlineSources& sources, const InitialTrimlineParams& params );

// The same for a jaw of the case: its scans, its arch, and its teeth's margins where the zero stage puts them.
DENTALGEOMETRY_API MR::Expected<InitialTrimline> buildInitialTrimline(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const InitialTrimlineParams& params );

// The line laid out again with the saved params, its key points put back on the scan vertices they were saved at.
DENTALGEOMETRY_API MR::Expected<InitialTrimline> restoreTrimline(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DataModel::RealGingivaTrimline& savedTrimline );

// Puts the saved key points onto the vertices of a line laid out with the same params; false when they differ or miss.
[[nodiscard]] DENTALGEOMETRY_API bool restoreKeyVerts(
    const MR::Mesh& gingivaScanMesh, const DataModel::RealGingivaTrimline& savedTrimline, InitialTrimline& trimline );

// The line as the gingiva scan keeps it: the positions of its key points and the params it was laid out with.
[[nodiscard]] DENTALGEOMETRY_API DataModel::RealGingivaTrimline makeSavedTrimline(
    const MR::Mesh& gingivaScanMesh, const InitialTrimline& trimline );

} // namespace RealGingiva
