#pragma once
#include "../exports.h"

#include "MarginRings.h"

#include "DataModel/DentalContainer.h"
#include "DataModel/RealGingivaParams.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRMeshFwd.h"

namespace RealGingiva
{

// What smoothing the crown rings did.
struct MarginCorrection
{
    size_t movedRingVertCount = 0;
    float maxRingShift = 0.f;
    size_t blendedVertCount = 0; // round the rings, moved by the fading shift
    size_t pushedOutVertCount = 0; // of those, the ones that came inside a tooth and were put back out
};

// Each crown ring left in the scan smoothed along itself and set into its tooth, the shift fading out round it.
[[nodiscard]] DENTALGEOMETRY_API MarginCorrection correctMargins(
    MR::Mesh& mesh, const RingLabels& ringLabels, const DentalContainer<const MR::Mesh*>& toothMeshes,
    const DentalContainer<MR::AffineXf3f>& toothXfs, const DataModel::MarginCorrectionParams& params );

} // namespace RealGingiva
