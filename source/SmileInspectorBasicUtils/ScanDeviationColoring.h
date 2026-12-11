#pragma once

#include "exports.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector.h"

#include <vector>

namespace Coloring
{

class DistanceColorMap;

/// One part of the model a scan is compared with - a jaw scan, a tooth, a gingiva - where it stands in the world
struct DeviationTarget
{
    const MR::Mesh* mesh = nullptr;
    MR::AffineXf3f xf;
};

struct DeviationStatistics
{
    /// signed, millimetres; zeros when no vertex was measured
    float min = 0.f;
    float max = 0.f;
    /// mean of the absolute distances
    float meanAbs = 0.f;
    /// share of the vertices no further than the tolerance, 0..1
    float withinTolerance = 0.f;
    size_t vertices = 0;
};

/// Signed distance from every valid vertex of @p mesh to the nearest of @p targets: positive where the vertex
/// is outside the model - material was taken off there - and negative where it is inside. The parts are searched
/// one by one, nothing is merged; the sign comes from the part that is nearest. No targets - all zeros
[[nodiscard]] BASICUTILS_API MR::VertScalars computeDeviations(
    const MR::Mesh& mesh, const MR::AffineXf3f& meshXf, const std::vector<DeviationTarget>& targets );

[[nodiscard]] BASICUTILS_API DeviationStatistics
computeDeviationStatistics( const MR::Mesh& mesh, const MR::VertScalars& deviations, const float tolerance );

/// Colours of the vertices by @p colorMap. A deviation past either end of its scale takes the colour of that
/// end, so that the largest ones - a region cut away - are the ones seen first
[[nodiscard]] BASICUTILS_API MR::VertColors colorDeviations(
    const MR::Mesh& mesh, const MR::VertScalars& deviations, const DistanceColorMap& colorMap );

} // namespace Coloring
