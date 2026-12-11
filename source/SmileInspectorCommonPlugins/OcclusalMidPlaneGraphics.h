#pragma once

#include "exports.h"

#include "CirclePlaneGraphics.h"

class OcclusalMidPlaneGraphics : public MR::Object
{
public:
    struct Params
    {
        CirclePlaneGraphics::Params::Colors occlusalPlaneColors;
        CirclePlaneGraphics::Params::Colors midPlaneColors;

        // These should not be duplicated ( just the same to be)
        bool highlightBorders = false;
        float radius = 0;
        int pointsCount = 0;
    };
    COREPLUGINS_API OcclusalMidPlaneGraphics( const Params& params );
    COREPLUGINS_API virtual ~OcclusalMidPlaneGraphics() override;
    COREPLUGINS_API void updatePosition(
        const MR::Vector3f& p, const MR::Vector3f& occlusal, const MR::Vector3f& facial, const MR::Vector3f& side );

    COREPLUGINS_API bool isOcclusalPlaneVisible() const;
    COREPLUGINS_API void setOcclusalPlaneVisible( bool v );
    COREPLUGINS_API void setOcclusalPlaneVisible( bool v, MR::ViewportMask viewportMask );

    COREPLUGINS_API bool isMidPlaneVisible() const;
    COREPLUGINS_API void setMidplanelVisible( bool v );
    COREPLUGINS_API void setMidplanelVisible( bool v, MR::ViewportMask viewportMask );

    COREPLUGINS_API bool isLateralPlaneVisible() const;
    COREPLUGINS_API void setLateralPlanelVisible( bool v );
    COREPLUGINS_API void setLateralPlanelVisible( bool v, MR::ViewportMask viewportMask );

    COREPLUGINS_API void setFacialDirection( MR::Vector3f direction );

    COREPLUGINS_API MR::Vector3f getOcclusalPlaneDirection() const;
    COREPLUGINS_API MR::Vector3f getMidPlaneDirection() const;

    COREPLUGINS_API float radius() const { return radius_; }
private:
    std::shared_ptr<CirclePlaneGraphics> occlusalPlaneGfx_;
    std::shared_ptr<CirclePlaneGraphics> midPlaneGfx_;
    std::shared_ptr<CirclePlaneGraphics> lateralPlaneGfx_;

    MR::Vector3f occlusal_;
    MR::Vector3f facial_;
    MR::Vector3f lateral_;
    float radius_{ 0.0f };
};
