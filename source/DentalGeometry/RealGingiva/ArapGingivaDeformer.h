#pragma once
#include "../exports.h"

#include "GingivaDeformerBase.h"
#include "RingMotionBlending.h"

#include "Geometry/PoissonSolver.h"

namespace RealGingiva
{

// Starts from the ring motion blending and refines it as rigid as possible: every one-ring of the scan keeps its shape
// and only turns, so the detail of the scan survives where the laplacian smooths it out, and a large tooth movement
// comes out as a rotation rather than a shear. Each round fits a rotation to every one-ring, then solves the positions
// those rotations ask for at once, with the system factorized when the deformer is prepared.
class ArapGingivaDeformer : public GingivaDeformerBase
{
public:
    explicit ArapGingivaDeformer( const DeformerParams& params ) : GingivaDeformerBase( params ) {}

    virtual DataModel::GingivaDeformerType type() const override { return DataModel::GingivaDeformerType::Arap; }
protected:
    DENTALGEOMETRY_API virtual MR::Expected<void> prepareSurface_(
        const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
        const std::vector<MarginRing>& rings ) override;

    [[nodiscard]] DENTALGEOMETRY_API virtual MR::Expected<void> deformSurfacePoints_(
        const DataModel::GingivaDeformerInput& input, const std::vector<RingMotion>& motions,
        MR::VertCoords& points ) const override;
private:
    // the rotation that best takes each rest one-ring onto where it sits in `points`, in the order of rotatedVertList_
    void fitRotations_(
        const MR::Mesh& zeroStageMesh, const MR::VertCoords& points, std::vector<MR::Matrix3f>& rotations ) const;
    // per free vertex, in the order of freeVertList_: its rest edges turned by the rotations, weighted
    void sumRotatedRestEdges_(
        const MR::Mesh& zeroStageMesh, const std::vector<MR::Matrix3f>& rotations,
        std::vector<MR::Vector3f>& rotatedRestEdgeSums ) const;
    [[nodiscard]] MR::Vector3f rotatedRestEdgeSum_(
        const MR::Mesh& zeroStageMesh, const std::vector<MR::Matrix3f>& rotations, MR::VertId v ) const;
    [[nodiscard]] const MR::Matrix3f& rotationOf_( const std::vector<MR::Matrix3f>& rotations, MR::VertId v ) const;

    RingMotionBlending ringBlending_;
    // cotangent weight per edge of the deformable zone, positive for the global step and bounded as MeshLib bounds it
    MR::UndirectedEdgeScalars edgeWeights_;
    // the free vertices and their neighbours, each fitted a rotation, and where each stands in that list, -1 for others
    std::vector<MR::VertId> rotatedVertList_;
    MR::Vector<int, MR::VertId> rotatedVertIndices_;
    // what the global step moves: the blended vertices without the rings and, when they are laid out anew, the patches
    std::vector<MR::VertId> freeVertList_;
    GeometryUtils::PoissonSolver globalStep_;
};

} // namespace RealGingiva
