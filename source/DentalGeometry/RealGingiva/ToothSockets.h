#pragma once
#include "../exports.h"

#include "DataModel/DentalContainer.h"
#include "DataModel/RealGingivaMarkup.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector.h"

#include <memory>

namespace GeometryUtils
{
class DisplacementSmoother;
} // namespace GeometryUtils

// The gingiva an extracted tooth leaves: on a stage without it, the shape the crown gave it, which nothing holds.
namespace RealGingiva
{

struct SocketSmoothingParams
{
    float blendWidth = 2.f; // mm from the gingiva that stays over which the smoothing fades in
    int relaxIterations = 25; // relax iterations after the membrane is pulled over the socket
};

// Per tooth: its patch and the collar within `radius` of its ring nearer to it than to any other ring, papillae split.
[[nodiscard]] DENTALGEOMETRY_API DentalContainer<MR::FaceBitSet> computeToothSockets(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, float radius );

// The sockets the markup keeps, or, for a zero stage saved without them, computed with the configured radius.
[[nodiscard]] DENTALGEOMETRY_API DentalContainer<MR::FaceBitSet> findToothSockets(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup );

// The sockets carried `reach` down the wall from their stretches of the cutting line, papillae split as above.
[[nodiscard]] DENTALGEOMETRY_API DentalContainer<MR::FaceBitSet> extendSocketsOntoWall(
    const MR::Mesh& zeroStageMesh, DentalContainer<MR::FaceBitSet> sockets, const MR::FaceBitSet& wallFaces,
    float reach );

// The smoothing of one set of sockets, prepared on the zero stage once for every stage that lacks the same teeth.
class SocketSmoother
{
public:
    DENTALGEOMETRY_API SocketSmoother(
        const MR::Mesh& zeroStageMesh, std::shared_ptr<const MR::MeshTopology> topology,
        const MR::FaceBitSet& socketFaces, const SocketSmoothingParams& params );
    DENTALGEOMETRY_API ~SocketSmoother();
    SocketSmoother( const SocketSmoother& ) = delete;
    SocketSmoother& operator=( const SocketSmoother& ) = delete;

    // Pulls a membrane over the moved sockets, holding the gingiva around them, and blends it in. Thread-safe.
    DENTALGEOMETRY_API void apply( MR::VertCoords& points ) const;
private:
    std::shared_ptr<const MR::MeshTopology> topology_;
    MR::VertBitSet freeVerts_;
    int relaxIterations_ = 0;
    std::unique_ptr<GeometryUtils::DisplacementSmoother> membrane_;
    // the reference the membrane interpolates from, so that it lays the positions themselves and not displacements
    MR::VertCoords originPoints_;
    // per free vertex, how much of the smoothing it takes: none at the gingiva that stays, all past the blend width
    MR::VertScalars blendWeights_;
};

} // namespace RealGingiva
