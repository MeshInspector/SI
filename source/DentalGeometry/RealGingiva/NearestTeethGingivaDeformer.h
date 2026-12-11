#pragma once
#include "../exports.h"

#include "GingivaDeformerBase.h"
#include "RingMotionBlending.h"

namespace RealGingiva
{

// Nothing but the ring motion blending: the cheapest deformer to follow the teeth with, and where ARAP starts.
class NearestTeethGingivaDeformer : public GingivaDeformerBase
{
public:
    explicit NearestTeethGingivaDeformer( const DeformerParams& params ) : GingivaDeformerBase( params ) {}

    virtual DataModel::GingivaDeformerType type() const override
    {
        return DataModel::GingivaDeformerType::FollowNearestTeeth;
    }
protected:
    DENTALGEOMETRY_API virtual MR::Expected<void> prepareSurface_(
        const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
        const std::vector<MarginRing>& rings ) override;

    [[nodiscard]] DENTALGEOMETRY_API virtual MR::Expected<void> deformSurfacePoints_(
        const DataModel::GingivaDeformerInput& input, const std::vector<RingMotion>& motions,
        MR::VertCoords& points ) const override;
private:
    RingMotionBlending ringBlending_;
};

} // namespace RealGingiva
