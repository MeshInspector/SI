#pragma once

#include "exports.h"

#include "DataModel/Aligner.h"
#include "DataModel/StageAndJaw.h"

#include <optional>

namespace DataModel
{
class PrintableModel;
} // namespace DataModel

namespace CaseExport
{

struct AlignerParams
{
    float voxelSize = FLT_MAX;
    float initialOffset = FLT_MAX;
    float thickness = FLT_MAX;
    float offsetFromMesh = FLT_MAX;
    float extraPosteriorThickness = FLT_MAX;

    bool operator==( const AlignerParams& other ) const = default;

    MLHELPERS_REFLECTED(("VoxelSize",voxelSize)("InitialOffset",initialOffset)("Thickness",thickness)("OffsetFromMesh",offsetFromMesh)("ExtraPosteriorThickness",extraPosteriorThickness))
};

// The aligner over the printable model of stageAndJaw; empty on failure, which is logged. DataModel::makeAligner
// makes the object from it.
DENTALGEOMETRY_API std::optional<DataModel::AlignerGeometry> generateAligner(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel, const StageAndJaw& stageAndJaw,
    const MR::ProgressCallback progressCallback, const AlignerParams& alignerParams );

} // namespace CaseExport
