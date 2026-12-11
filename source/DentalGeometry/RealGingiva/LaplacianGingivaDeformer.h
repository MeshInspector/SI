#pragma once
#include "../exports.h"

#include "GingivaDeformerBase.h"

#include "MRMesh/MRMeshTopology.h"

#include <memory>

namespace MR
{
class Laplacian;
} // namespace MR

namespace RealGingiva
{

// Pins every margin ring to where its tooth carries it, holds the gingiva behind the last molars in place, and lets a
// laplacian decide about everything between them. Keeps the fine detail of the scan.
class LaplacianGingivaDeformer : public GingivaDeformerBase
{
public:
    DENTALGEOMETRY_API explicit LaplacianGingivaDeformer( const DeformerParams& params );
    DENTALGEOMETRY_API ~LaplacianGingivaDeformer() override;

    virtual DataModel::GingivaDeformerType type() const override { return DataModel::GingivaDeformerType::Laplacian; }
protected:
    DENTALGEOMETRY_API virtual MR::Expected<void> prepareSurface_(
        const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
        const std::vector<MarginRing>& rings ) override;

    [[nodiscard]] DENTALGEOMETRY_API virtual MR::Expected<void> deformSurfacePoints_(
        const DataModel::GingivaDeformerInput& input, const std::vector<RingMotion>& motions,
        MR::VertCoords& points ) const override;
private:
    // the zero stage without its wall and base: the solver refers to it
    MR::MeshTopology surfaceTopology_;
    // stays empty: the solver is initialized from the zero stage and never reads these afterwards
    MR::VertCoords unusedSolverPoints_;
    // factorized once in prepare, so the stages solve it side by side
    std::unique_ptr<MR::Laplacian> laplacian_;
};

} // namespace RealGingiva
